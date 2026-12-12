/**
 * @file TestTseProcessor.cpp
 * @brief TSE 处理器骨架单测：延迟/直通、软闸行为、状态复位、实时性
 *
 * 覆盖风险：
 *   1. 延迟漂移 —— 前后端按 20ms 帧对齐，处理器必须输出恒定量，否则会累积成
 *      越来越大的音画不同步；
 *   2. 软闸切碎字间停顿 —— 表现为「电报音」，需要 hangover + 最短语音段保护；
 *   3. 模型异常断音 —— provider 失败必须回退恒等掩码而不是静音。
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>

#include "nevo/core/audio/TseProcessor.h"
#include "nevo/core/audio/dsp/SoftGate.h"

namespace nevo {
namespace {

constexpr uint32_t kSampleRate = 16000;
constexpr uint32_t kHop = 320;

std::vector<float> makeNoise(uint32_t frames, float amplitude, uint32_t seed = 1) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-amplitude, amplitude);
    std::vector<float> out(frames);
    for (auto& v : out) v = dist(rng);
    return out;
}

std::vector<float> makeTone(uint32_t frames, float amplitude, float freq = 440.0f) {
    std::vector<float> out(frames);
    for (uint32_t i = 0; i < frames; ++i) {
        out[i] = amplitude *
                 std::sin(2.0f * 3.14159265358979f * freq * static_cast<float>(i) /
                          static_cast<float>(kSampleRate));
    }
    return out;
}

float rms(const std::vector<float>& x, size_t from, size_t to) {
    to = std::min(to, x.size());
    if (from >= to) return 0.0f;
    double sum = 0.0;
    for (size_t i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
    return static_cast<float>(std::sqrt(sum / static_cast<double>(to - from)));
}

/// 逐样本处理（按 hop 对齐），把输出追加到 out
void feed(TseProcessor& proc, const std::vector<float>& in, std::vector<float>& out,
          uint32_t chunk = kHop) {
    std::vector<float> block(chunk, 0.0f);
    for (size_t pos = 0; pos < in.size(); pos += chunk) {
        const uint32_t n = static_cast<uint32_t>(std::min<size_t>(chunk, in.size() - pos));
        proc.process(in.data() + pos, block.data(), n);
        out.insert(out.end(), block.begin(), block.begin() + n);
    }
}

/// 固定增益掩码（模拟模型的复比掩码输出）
class FixedMaskProvider : public TseMaskProvider {
public:
    explicit FixedMaskProvider(float gain, bool succeed = true)
        : gain_(gain), succeed_(succeed) {}

    bool estimate(const float*, uint32_t bins, float* mask) override {
        ++calls;
        if (!succeed_) return false;
        for (uint32_t k = 0; k < bins; ++k) {
            mask[static_cast<size_t>(k) * 2] = gain_;
            mask[static_cast<size_t>(k) * 2 + 1] = 0.0f;
        }
        return true;
    }

    void reset() override { ++resets; }

    float gain_;
    bool succeed_;
    int calls = 0;
    int resets = 0;
};

// ---------------------------------------------------------------------------
// 延迟与直通
// ---------------------------------------------------------------------------

TEST(TseProcessorTest, BypassIsPureDelay) {
    TseProcessor::Config config;
    config.bypass = true;
    TseProcessor proc(config);

    const auto input = makeNoise(kHop * 60, 0.4f, 3);
    std::vector<float> out;
    feed(proc, input, out);

    ASSERT_EQ(out.size(), input.size());
    const uint32_t latency = proc.latencySamples();
    ASSERT_EQ(latency, kHop) << "默认配置的算法延迟应为 1 个 hop";

    for (uint32_t i = 0; i < latency; ++i) {
        EXPECT_FLOAT_EQ(out[i], 0.0f) << "预热样本应静音，index " << i;
    }
    float max_err = 0.0f;
    for (size_t i = latency; i < out.size(); ++i) {
        max_err = std::max(max_err, std::fabs(out[i] - input[i - latency]));
    }
    EXPECT_LT(max_err, 2e-5f) << "旁路必须是纯延迟，max err = " << max_err;
}

TEST(TseProcessorTest, IdentityThroughputMatchesInput) {
    // 未接模型时是恒等掩码 + 软闸；用足够大的语音电平让软闸全开
    TseProcessor proc;
    const auto input = makeTone(kHop * 100, 0.1f);
    std::vector<float> out;
    feed(proc, input, out);

    const uint32_t latency = proc.latencySamples();
    const size_t tail_from = input.size() / 2;
    const float in_rms = rms(input, tail_from, input.size());
    const float out_rms = rms(out, tail_from, out.size());
    EXPECT_NEAR(out_rms / in_rms, 1.0f, 0.05f) << "软闸打开后应无衰减";
    EXPECT_GT(proc.stats().gate_open_blocks, 0u);
    (void)latency;
}

// ---------------------------------------------------------------------------
// 软闸
// ---------------------------------------------------------------------------

TEST(TseProcessorTest, SilenceKeepsGateClosedWithComfortNoise) {
    TseProcessor proc;
    const auto input = std::vector<float>(kHop * 100, 0.0f);
    std::vector<float> out;
    feed(proc, input, out);

    EXPECT_EQ(proc.stats().gate_open_blocks, 0u);
    EXPECT_EQ(proc.gate().closedFrames() > 0, true);

    const float tail_rms = rms(out, out.size() / 2, out.size());
    EXPECT_LT(tail_rms, 2e-3f) << "关门后应压到 -34dB 以下";
    EXPECT_GT(tail_rms, 1e-5f) << "应注入舒适噪声，而不是绝对静音";
}

TEST(TseProcessorTest, GateClosesAfterHangoverWhenSpeechStops) {
    TseProcessor proc;
    const uint32_t speech = kHop * 40;   // 800ms 语音
    const uint32_t silence = kHop * 40;  // 800ms 静音
    std::vector<float> input = makeTone(speech, 0.1f);
    input.resize(speech + silence, 0.0f);

    std::vector<float> out;
    feed(proc, input, out);

    // 语音段末尾应已全开
    const float speech_out = rms(out, speech * 3 / 4, speech);
    EXPECT_GT(speech_out, 0.05f) << "语音段应基本无衰减";

    // 静音开始 300ms 后（hangover 160ms 已过）应明显压住
    const size_t check_from = speech + kHop * 15;
    const float silence_out = rms(out, check_from, out.size());
    EXPECT_LT(silence_out, 5e-3f) << "停止说话后应快速压到静音";
}

TEST(TseProcessorTest, GateTransitionsHaveNoClicks) {
    TseProcessor proc;
    std::vector<float> input = makeTone(kHop * 30, 0.1f);
    input.resize(kHop * 60, 0.0f);

    std::vector<float> out;
    feed(proc, input, out);

    // 440Hz 正弦本身的逐样本差约 2π*440/16000*0.1 ≈ 0.017；
    // 开门/关门若引入突变，会出现远大于此的跳变
    float max_step = 0.0f;
    for (size_t i = 1 + proc.latencySamples(); i < out.size(); ++i) {
        max_step = std::max(max_step, std::fabs(out[i] - out[i - 1]));
    }
    EXPECT_LT(max_step, 0.05f) << "软闸切换不应产生爆音，max step = " << max_step;
}

TEST(SoftGateTest, HysteresisAndHangover) {
    SoftGate::Config config;
    config.energy_open_dbfs = -200.0f;  // 让能量回退不干扰，改用显式得分
    config.energy_close_dbfs = -201.0f;
    SoftGate gate(config);

    // 低于开门阈值：不开
    gate.update(-30.0f, 0.30f);
    gate.update(-30.0f, 0.30f);
    EXPECT_FALSE(gate.isOpen());

    // 达到开门阈值并满足最短语音帧数
    for (int i = 0; i < 3; ++i) gate.update(-30.0f, 0.9f);
    EXPECT_TRUE(gate.isOpen());

    // 掉到关门阈值以上：保持
    for (uint32_t i = 0; i < config.hangover_frames; ++i) gate.update(-30.0f, 0.4f);
    EXPECT_TRUE(gate.isOpen()) << "hangover 期间应保持开启";

    // 继续低于关门阈值：hangover 耗尽后关门
    for (uint32_t i = 0; i < config.hangover_frames + 1; ++i) gate.update(-30.0f, 0.1f);
    EXPECT_FALSE(gate.isOpen());
}

TEST(SoftGateTest, SingleBlipDoesNotOpen) {
    SoftGate::Config config;
    SoftGate gate(config);
    gate.update(-20.0f, 0.99f);  // 只有一帧
    EXPECT_FALSE(gate.isOpen()) << "单帧高分不应开门（防爆音）";
    for (int i = 0; i < 3; ++i) gate.update(-60.0f, 0.0f);
    EXPECT_FALSE(gate.isOpen());
}

TEST(SoftGateTest, DisabledGateIsTransparent) {
    SoftGate::Config config;
    config.enabled = false;
    SoftGate gate(config);
    gate.update(-80.0f, 0.0f);
    for (uint32_t i = 0; i < gate.config().hop_size; ++i) {
        EXPECT_FLOAT_EQ(gate.gains()[i], 1.0f);
        EXPECT_FLOAT_EQ(gate.comfortNoise()[i], 0.0f);
    }
}

TEST(SoftGateTest, EnergyFallbackMapsDbToScore) {
    SoftGate::Config config;
    config.energy_open_dbfs = -45.0f;
    config.energy_close_dbfs = -55.0f;
    config.hangover_frames = 0;
    config.min_speech_frames = 1;
    SoftGate gate(config);

    for (int i = 0; i < 4; ++i) gate.update(-20.0f);  // 远高于开门阈值
    EXPECT_TRUE(gate.isOpen());

    for (int i = 0; i < 8; ++i) gate.update(-70.0f);  // 远低于关门阈值
    EXPECT_FALSE(gate.isOpen());
}

TEST(SoftGateTest, ComfortNoiseOnlyWhileClosing) {
    SoftGate::Config config;
    config.min_speech_frames = 1;
    config.hangover_frames = 0;
    SoftGate gate(config);

    gate.update(-20.0f, 1.0f);
    for (int i = 0; i < 80; ++i) gate.update(-20.0f, 1.0f);
    ASSERT_TRUE(gate.isOpen());
    for (uint32_t i = 0; i < config.hop_size; ++i) {
        EXPECT_FLOAT_EQ(gate.comfortNoise()[i], 0.0f) << "开门时不应有噪声";
    }

    for (int i = 0; i < 200; ++i) gate.update(-70.0f, 0.0f);
    ASSERT_FALSE(gate.isOpen());
    float peak = 0.0f;
    for (uint32_t i = 0; i < config.hop_size; ++i) {
        peak = std::max(peak, std::fabs(gate.comfortNoise()[i]));
    }
    EXPECT_GT(peak, 0.0f) << "关门时应注入舒适噪声";
    EXPECT_LT(peak, 2e-3f) << "舒适噪声应远低于语音电平";
}

TEST(SoftGateTest, AdaptiveComfortNoiseFollowsRoomFloor) {
    SoftGate::Config config;
    config.min_speech_frames = 1;
    config.hangover_frames = 0;
    SoftGate gate(config);

    // 房间底噪 -50dBFS：始终关门，底噪估计应慢慢升到 -50
    for (int i = 0; i < 2000; ++i) gate.update(-50.0f, 0.0f);
    ASSERT_FALSE(gate.isOpen());
    EXPECT_NEAR(gate.noiseFloorDbfs(), -50.0f, 3.0f) << "底噪应跟到 -50dBFS 附近";

    float peak = 0.0f;
    for (uint32_t i = 0; i < config.hop_size; ++i) {
        peak = std::max(peak, std::fabs(gate.comfortNoise()[i]));
    }
    const float room_rms = std::pow(10.0f, -50.0f / 20.0f);
    EXPECT_LT(peak, room_rms * 1.5f) << "舒适噪声不该比房间底噪还响";
    EXPECT_GT(peak, room_rms * 0.05f) << "也不该小到听不见";

    // 很安静的房间：底噪被下限兜住，注入量跟着降下来
    SoftGate quiet(config);
    for (int i = 0; i < 400; ++i) quiet.update(-95.0f, 0.0f);
    EXPECT_NEAR(quiet.noiseFloorDbfs(), -80.0f, 1.0f) << "低于下限时按 noise_floor_min_dbfs 截断";
    float quiet_peak = 0.0f;
    for (uint32_t i = 0; i < config.hop_size; ++i) {
        quiet_peak = std::max(quiet_peak, std::fabs(quiet.comfortNoise()[i]));
    }
    EXPECT_LT(quiet_peak, peak * 0.2f) << "安静房间的舒适噪声应明显更小";
}

// ---------------------------------------------------------------------------
// 健壮性
// ---------------------------------------------------------------------------

TEST(TseProcessorTest, ProviderFailureFallsBackToIdentity) {
    FixedMaskProvider provider(0.0f, /*succeed=*/false);
    TseProcessor proc(TseProcessor::Config{}, &provider);

    const auto input = makeTone(kHop * 60, 0.1f);
    std::vector<float> out;
    feed(proc, input, out);

    EXPECT_GT(proc.stats().mask_failures, 0u);
    // 回退恒等掩码：软闸打开后应与输入一致
    const float in_rms = rms(input, input.size() * 3 / 4, input.size());
    const float out_rms = rms(out, out.size() * 3 / 4, out.size());
    EXPECT_NEAR(out_rms / in_rms, 1.0f, 0.05f);
}

TEST(TseProcessorTest, MaskProviderIsApplied) {
    FixedMaskProvider provider(0.5f);
    TseProcessor proc(TseProcessor::Config{}, &provider);

    const auto input = makeTone(kHop * 60, 0.1f);
    std::vector<float> out;
    feed(proc, input, out);

    EXPECT_GT(provider.calls, 0);
    const float in_rms = rms(input, input.size() * 3 / 4, input.size());
    const float out_rms = rms(out, out.size() * 3 / 4, out.size());
    EXPECT_NEAR(out_rms / in_rms, 0.5f, 0.03f);
}

TEST(TseProcessorTest, ResetRestoresInitialState) {
    TseProcessor proc;
    const auto input = makeNoise(kHop * 40, 0.3f, 11);

    std::vector<float> first, second;
    feed(proc, input, first);
    proc.reset();
    feed(proc, input, second);

    ASSERT_EQ(first.size(), second.size());
    for (size_t i = 0; i < first.size(); ++i) {
        EXPECT_FLOAT_EQ(first[i], second[i]) << "index " << i;
    }
}

TEST(TseProcessorTest, InPlaceProcessingMatchesOutOfPlace) {
    const auto input = makeNoise(kHop * 40, 0.3f, 12);

    TseProcessor a;
    std::vector<float> ref;
    feed(a, input, ref);

    TseProcessor b;
    std::vector<float> inout = input;
    for (size_t pos = 0; pos + kHop <= inout.size(); pos += kHop) {
        b.process(inout.data() + pos, inout.data() + pos, kHop);
    }

    ASSERT_EQ(inout.size(), ref.size());
    for (size_t i = 0; i < inout.size(); ++i) {
        EXPECT_FLOAT_EQ(inout[i], ref[i]) << "index " << i;
    }
}

TEST(TseProcessorTest, ChunkSizeDoesNotChangeOutput) {
    const auto input = makeNoise(kHop * 100, 0.3f, 13);

    TseProcessor a;
    TseProcessor b;
    TseProcessor c;
    std::vector<float> out_a, out_b, out_c;
    feed(a, input, out_a, kHop);
    feed(b, input, out_b, kHop * 5);
    feed(c, input, out_c, kHop * 10);

    ASSERT_EQ(out_a.size(), out_b.size());
    ASSERT_EQ(out_a.size(), out_c.size());
    for (size_t i = 0; i < out_a.size(); ++i) {
        EXPECT_FLOAT_EQ(out_a[i], out_b[i]) << "index " << i;
        EXPECT_FLOAT_EQ(out_a[i], out_c[i]) << "index " << i;
    }
}

TEST(TseProcessorTest, UnalignedFramesDoNotCrashOrLoseLength) {
    TseProcessor proc;
    const auto input = makeNoise(16000, 0.2f, 14);
    std::vector<float> out;
    feed(proc, input, out, 173);  // 故意用一个不整除 hop 的块长

    EXPECT_EQ(out.size(), input.size());
    // 最后一帧需要后续 hop 的样本才能算完，因此比 16000/320 少一帧
    EXPECT_EQ(proc.stats().frames, static_cast<uint64_t>(16000 / kHop - 1));
}

TEST(TseProcessorTest, LatencyScalesWithWindowSize) {
    TseProcessor def;
    EXPECT_EQ(def.latencySamples(), 320u);

    TseProcessor::Config half{};
    half.fft_size = 512;
    half.hop_size = 256;
    TseProcessor half_overlap(half);
    EXPECT_EQ(half_overlap.latencySamples(), 256u);

    TseProcessor::Config wide{};
    wide.fft_size = 1024;
    wide.hop_size = 320;
    TseProcessor wide_hop(wide);
    // ceil((1024-320)/320) = 3 个 hop
    EXPECT_EQ(wide_hop.latencySamples(), 960u);
}

// ---------------------------------------------------------------------------
// 实时性
// ---------------------------------------------------------------------------

TEST(TseProcessorTest, RealTimeFactorIsComfortablyBelowOne) {
    TseProcessor proc;
    const auto input = makeNoise(kSampleRate * 10, 0.3f, 15);
    std::vector<float> out(input.size(), 0.0f);

    const auto start = std::chrono::steady_clock::now();
    for (size_t pos = 0; pos < input.size(); pos += kHop) {
        proc.process(input.data() + pos, out.data() + pos, kHop);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const double seconds = std::chrono::duration<double>(elapsed).count();
    const double rtf = seconds / (static_cast<double>(input.size()) / kSampleRate);

    std::cout << "[ RTF ] 16kHz 单声道: " << rtf << " (" << seconds * 1000.0 << " ms / 10s 音频)"
              << std::endl;
    EXPECT_LT(rtf, 0.1) << "纯 DSP 路径应远快于实时，实测 RTF=" << rtf;
}

} // namespace
} // namespace nevo
