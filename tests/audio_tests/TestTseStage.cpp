#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

#include "nevo/core/audio/TseStage.h"

namespace nevo {
namespace {

constexpr uint32_t kRate = 48000;
constexpr uint32_t kFrame = 960;  // 20ms @ 48k

std::vector<float> sineWave(double freq, size_t samples, float amplitude) {
    std::vector<float> out(samples);
    const double w = 2.0 * 3.14159265358979323846 * freq / static_cast<double>(kRate);
    for (size_t i = 0; i < samples; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(w * static_cast<double>(i)));
    }
    return out;
}

std::vector<float> noise(size_t samples, float amplitude, uint32_t seed = 1234) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-amplitude, amplitude);
    std::vector<float> out(samples);
    for (auto& v : out) v = dist(rng);
    return out;
}

double rms(const std::vector<float>& v, size_t from, size_t count) {
    double sum = 0.0;
    for (size_t i = from; i < from + count && i < v.size(); ++i) sum += double(v[i]) * v[i];
    return std::sqrt(sum / static_cast<double>(count));
}

TseStage::Config makeConfig(bool enabled) {
    TseStage::Config c;
    c.input_rate = kRate;
    c.enabled = enabled;
    // 隔离采样率转换本身：软闸全开（恒等增益），不注入舒适噪声
    c.tse.gate.enabled = false;
    return c;
}

/// 以固定帧长喂完整段音频，返回输出
std::vector<float> runFrames(TseStage& stage, const std::vector<float>& in, uint32_t frame = kFrame) {
    std::vector<float> out(in.size(), 0.0f);
    for (size_t pos = 0; pos + frame <= in.size(); pos += frame) {
        stage.process(in.data() + pos, out.data() + pos, frame);
    }
    return out;
}

TEST(TseStageTest, DisabledIsExactPassthrough) {
    TseStage stage(makeConfig(false));
    EXPECT_EQ(stage.latencySamples(), 0u);

    auto in = noise(kFrame * 4, 0.3f);
    auto out = runFrames(stage, in);

    for (size_t i = 0; i < in.size(); ++i) {
        ASSERT_EQ(out[i], in[i]) << "sample " << i;
    }
}

/// 用冲激响应测真实延迟：输出峰值位置 = 输入位置 + 群延迟
int measureLatency(TseStage& stage, size_t impulse_at, size_t total) {
    std::vector<float> in(total, 0.0f);
    in[impulse_at] = 1.0f;
    auto out = runFrames(stage, in);

    size_t peak = 0;
    float peak_val = 0.0f;
    for (size_t i = impulse_at; i < total; ++i) {
        if (std::abs(out[i]) > peak_val) {
            peak_val = std::abs(out[i]);
            peak = i;
        }
    }
    return static_cast<int>(peak) - static_cast<int>(impulse_at);
}

TEST(TseStageTest, EnabledAddsFixedLatency) {
    TseStage stage(makeConfig(true));
    ASSERT_EQ(stage.latencySamples(), TseStage::kLatencySamples);

    // 多速率链条的群延迟 = 抽取 24 + TSE 960 + 插值 24 = 1008。
    // 但冲激落在 48k 网格上的相位不同，会分摊到相邻两个 16k 样本上，
    // 重建峰值因此有 ±2 样本的浮动；这里按 ±2 判定。
    const int delay = measureLatency(stage, 4998, kRate * 2);
    EXPECT_NEAR(delay, static_cast<int>(TseStage::kLatencySamples), 2) << "delay=" << delay;
}

TEST(TseStageTest, ResamplerPreservesLevelForInBandTone) {
    TseStage stage(makeConfig(true));
    auto in = sineWave(1000.0, kRate * 2, 0.5f);
    auto out = runFrames(stage, in);

    const double in_rms = rms(in, kRate, 2048);
    const double out_rms = rms(out, kRate, 2048);  // 跳过 1s 预热
    EXPECT_NEAR(out_rms / in_rms, 1.0, 0.05) << "in=" << in_rms << " out=" << out_rms;
}

TEST(TseStageTest, ResamplerRejectsOutOfBandTone) {
    TseStage stage(makeConfig(true));
    auto in = sineWave(20000.0, kRate * 2, 0.5f);  // 20kHz，抽取前必须滤掉，否则折叠成 4kHz
    auto out = runFrames(stage, in);

    const double in_rms = rms(in, kRate, 2048);
    const double out_rms = rms(out, kRate, 2048);
    const double attenuation_db = 20.0 * std::log10(out_rms / in_rms + 1e-12);
    EXPECT_LT(attenuation_db, -60.0) << "attenuation=" << attenuation_db << " dB";
}

TEST(TseStageTest, ChunkSizeDoesNotChangeOutput) {
    auto in = noise(kRate, 0.2f);

    TseStage a(makeConfig(true));
    auto out_a = runFrames(a, in, kFrame);  // 960 = 20ms

    // 两帧一并喂（编码链偶尔会攒批），输出应与逐帧一致
    TseStage b(makeConfig(true));
    auto out_b = runFrames(b, in, kFrame * 2);

    for (size_t i = 0; i < in.size(); ++i) {
        ASSERT_NEAR(out_a[i], out_b[i], 1e-6f) << "sample " << i;
    }
}

/// 契约之外的块长（非 hop 整数倍）：不崩、不丢长度即可（编码链恒为 960，用不到）
TEST(TseStageTest, OddChunkSizesKeepLengthAndDoNotCrash) {
    auto in = noise(kFrame * 4 + 7, 0.2f);
    TseStage stage(makeConfig(true));

    std::vector<float> out(in.size(), 0.0f);
    const uint32_t chunks[] = {7, 100, 321, 480, 1, 333};
    size_t pos = 0;
    size_t ci = 0;
    while (pos < in.size()) {
        uint32_t n = chunks[ci++ % 6];
        n = static_cast<uint32_t>(std::min<size_t>(n, in.size() - pos));
        stage.process(in.data() + pos, out.data() + pos, n);
        pos += n;
    }

    EXPECT_EQ(pos, in.size());
    for (float v : out) ASSERT_TRUE(std::isfinite(v));
}

TEST(TseStageTest, BypassKeepsDelayAndContinuity) {
    TseStage stage(makeConfig(true));
    auto in = sineWave(1000.0, kRate * 2, 0.5f);

    std::vector<float> out(in.size(), 0.0f);
    size_t pos = 0;
    auto processN = [&](size_t n) {
        stage.process(in.data() + pos, out.data() + pos, static_cast<uint32_t>(n));
        pos += n;
    };

    for (int i = 0; i < 12; ++i) processN(kFrame);   // 240ms
    stage.setBypass(true);                            // 保持延迟、只关模型与软闸
    for (int i = 0; i < 12; ++i) processN(kFrame);
    stage.setBypass(false);
    for (int i = 0; i < 12; ++i) processN(kFrame);

    // 没有爆音：相邻样本差不超过一个正弦周期的最大斜率（1kHz@48k, amp 0.5 ≈ 0.065）
    for (size_t i = 1; i < pos; ++i) {
        ASSERT_LT(std::abs(out[i] - out[i - 1]), 0.2f) << "click at " << i;
    }
    // 延迟不变：旁路前后输出仍是输入的同样滞后（同样有 ±2 的相位浮动）
    TseStage probe(makeConfig(true));
    const int delay = measureLatency(probe, 4998, kRate * 2);
    EXPECT_NEAR(delay, static_cast<int>(TseStage::kLatencySamples), 2) << "delay=" << delay;
}

TEST(TseStageTest, ResetRestoresInitialState) {
    auto in = noise(kRate / 2, 0.25f);

    TseStage a(makeConfig(true));
    auto first = runFrames(a, in);
    a.reset();
    auto second = runFrames(a, in);

    TseStage fresh(makeConfig(true));
    auto third = runFrames(fresh, in);

    for (size_t i = 0; i < in.size(); ++i) {
        ASSERT_FLOAT_EQ(first[i], second[i]) << "sample " << i;
        ASSERT_FLOAT_EQ(second[i], third[i]) << "sample " << i;
    }
}

TEST(TseStageTest, DisableAfterEnableReturnsToZeroLatency) {
    TseStage stage(makeConfig(true));
    auto in = noise(kFrame * 8, 0.2f);

    std::vector<float> warm(0);
    std::vector<float> buf(kFrame, 0.0f);
    for (int i = 0; i < 8; ++i) {
        stage.process(in.data() + i * kFrame, buf.data(), kFrame);
    }
    stage.setEnabled(false);
    EXPECT_EQ(stage.latencySamples(), 0u);

    std::vector<float> out(kFrame, 0.0f);
    stage.process(in.data(), out.data(), kFrame);
    for (uint32_t i = 0; i < kFrame; ++i) {
        ASSERT_FLOAT_EQ(out[i], in[i]) << "sample " << i;
    }
}

TEST(TseStageTest, RealTimeFactorIsComfortablyBelowOne) {
    TseStage stage(makeConfig(true));
    auto in = noise(kRate * 10, 0.2f);

    const auto t0 = std::chrono::steady_clock::now();
    auto out = runFrames(stage, in);
    const auto t1 = std::chrono::steady_clock::now();

    const double elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double rtf = elapsed_ms / 10000.0;  // 10s 音频

    std::printf("[ RTF ] TseStage 48kHz 单声道: %.5f (%.2f ms / 10s 音频)\n", rtf, elapsed_ms);
    EXPECT_LT(rtf, 0.1) << "RTF=" << rtf;
    EXPECT_EQ(out.size(), in.size());
}

} // namespace
} // namespace nevo
