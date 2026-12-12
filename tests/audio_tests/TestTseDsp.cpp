/**
 * @file TestTseDsp.cpp
 * @brief TSE 前端 DSP 单测：FFT 正确性、STFT 完美重构、掩码与边界
 *
 * 覆盖风险：STFT/iSTFT 是整条目标说话人提取链路的底座。
 * 分块状态管理一旦有偏差，会表现为持续的低频嗡声或周期性爆音，
 * 而且这种问题在听感上很难定位，必须在单测里用「完美重构」焊死。
 */

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "nevo/core/audio/dsp/Fft.h"
#include "nevo/core/audio/dsp/Stft.h"

namespace nevo {
namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> makeNoise(uint32_t frames, float amplitude, uint32_t seed = 42) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-amplitude, amplitude);
    std::vector<float> out(frames);
    for (auto& v : out) v = dist(rng);
    return out;
}

/// 用 Stft 把一个较长的输入按 hop 切帧处理，返回拼接后的输出
std::vector<float> stftRoundTrip(const Stft::Config& config,
                                 const std::vector<float>& input,
                                 const std::vector<float>* mask) {
    Stft stft(config);
    const uint32_t hop = config.hop_size;
    const uint32_t fft = config.fft_size;
    const uint32_t frames = static_cast<uint32_t>(input.size()) / hop;

    std::vector<float> out(static_cast<size_t>(frames) * hop, 0.0f);
    std::vector<float> frame(fft, 0.0f);
    std::vector<float> block(hop, 0.0f);

    for (uint32_t k = 0; k < frames; ++k) {
        for (uint32_t i = 0; i < fft; ++i) {
            const uint64_t idx = static_cast<uint64_t>(k) * hop + i;
            frame[i] = (idx < input.size()) ? input[static_cast<size_t>(idx)] : 0.0f;
        }
        stft.analyze(frame.data());
        stft.synthesize(mask != nullptr ? mask->data() : nullptr, block.data());
        for (uint32_t i = 0; i < hop; ++i) {
            out[static_cast<size_t>(k) * hop + i] = block[i];
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// FFT
// ---------------------------------------------------------------------------

TEST(FftTest, ForwardInverseRoundTrip) {
    constexpr uint32_t kSize = 512;
    Fft fft(kSize);
    auto re = makeNoise(kSize, 1.0f);
    auto im = makeNoise(kSize, 1.0f, 7);
    const auto re0 = re;
    const auto im0 = im;

    fft.forward(re.data(), im.data());
    fft.inverse(re.data(), im.data());

    for (uint32_t i = 0; i < kSize; ++i) {
        EXPECT_NEAR(re[i], re0[i], 1e-5f) << "index " << i;
        EXPECT_NEAR(im[i], im0[i], 1e-5f) << "index " << i;
    }
}

TEST(FftTest, ImpulseHasFlatSpectrum) {
    constexpr uint32_t kSize = 256;
    Fft fft(kSize);
    std::vector<float> re(kSize, 0.0f), im(kSize, 0.0f);
    re[0] = 1.0f;

    fft.forward(re.data(), im.data());
    for (uint32_t k = 0; k < kSize; ++k) {
        EXPECT_NEAR(re[k], 1.0f, 1e-6f);
        EXPECT_NEAR(im[k], 0.0f, 1e-6f);
    }
}

TEST(FftTest, SinePeaksAtExpectedBin) {
    constexpr uint32_t kSize = 512;
    constexpr uint32_t kBin = 37;
    Fft fft(kSize);
    std::vector<float> re(kSize), im(kSize, 0.0f);
    for (uint32_t n = 0; n < kSize; ++n) {
        re[n] = static_cast<float>(std::sin(2.0 * kPi * kBin * n / kSize));
    }

    fft.forward(re.data(), im.data());

    // 单频正弦的能量应集中在 ±kBin 两个频点上，幅度 N/2
    for (uint32_t k = 1; k < kSize / 2; ++k) {
        const float mag = std::hypot(re[k], im[k]);
        if (k == kBin) {
            EXPECT_NEAR(mag, kSize / 2.0f, 1.0f);
        } else {
            EXPECT_LT(mag, 1.0f) << "leakage at bin " << k;
        }
    }
}

TEST(FftTest, RejectsNonPowerOfTwo) {
    EXPECT_THROW(Fft(300), std::invalid_argument);
    EXPECT_THROW(Fft(0), std::invalid_argument);
    EXPECT_NO_THROW(Fft(2));
}

// ---------------------------------------------------------------------------
// STFT 完美重构
// ---------------------------------------------------------------------------

TEST(StftTest, PerfectReconstructionWithIdentityMask) {
    const Stft::Config config{512, 320};
    const auto input = makeNoise(16000, 0.5f);
    const auto out = stftRoundTrip(config, input, nullptr);

    // hop=320 时每帧都能立即出块，输出块 k 的内容就是输入 [k*hop, (k+1)*hop)
    ASSERT_EQ(out.size(), input.size());
    float max_err = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        max_err = std::max(max_err, std::fabs(out[i] - input[i]));
    }
    EXPECT_LT(max_err, 2e-5f) << "max abs error = " << max_err;
}

TEST(StftTest, PerfectReconstructionAtHalfOverlap) {
    const Stft::Config config{512, 256};
    const auto input = makeNoise(16000, 0.5f, 99);
    const auto out = stftRoundTrip(config, input, nullptr);

    float max_err = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        max_err = std::max(max_err, std::fabs(out[i] - input[i]));
    }
    EXPECT_LT(max_err, 2e-5f) << "max abs error = " << max_err;
}

TEST(StftTest, ConstantHalfMaskHalvesAmplitude) {
    const Stft::Config config{512, 320};
    const auto input = makeNoise(8000, 0.5f, 5);

    std::vector<float> mask(static_cast<size_t>(config.fft_size / 2 + 1) * 2, 0.0f);
    for (size_t k = 0; k < mask.size() / 2; ++k) {
        mask[k * 2] = 0.5f;  // 实部 0.5，虚部 0
    }
    const auto out = stftRoundTrip(config, input, &mask);

    float max_err = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        max_err = std::max(max_err, std::fabs(out[i] - 0.5f * input[i]));
    }
    EXPECT_LT(max_err, 2e-5f) << "max abs error = " << max_err;
}

TEST(StftTest, ZeroMaskSilencesOutput) {
    const Stft::Config config{512, 320};
    const auto input = makeNoise(8000, 0.5f, 6);
    std::vector<float> mask(static_cast<size_t>(config.fft_size / 2 + 1) * 2, 0.0f);
    const auto out = stftRoundTrip(config, input, &mask);

    for (float v : out) {
        EXPECT_NEAR(v, 0.0f, 1e-6f);
    }
}

TEST(StftTest, ResetRestoresInitialState) {
    const Stft::Config config{512, 320};
    const auto input = makeNoise(8000, 0.5f, 8);

    Stft stft(config);
    std::vector<float> frame(config.fft_size, 0.0f);
    std::vector<float> block(config.hop_size, 0.0f);

    auto run = [&](std::vector<float>& out) {
        out.resize(input.size(), 0.0f);
        for (size_t k = 0; k * config.hop_size < input.size(); ++k) {
            for (uint32_t i = 0; i < config.fft_size; ++i) {
                const size_t idx = k * config.hop_size + i;
                frame[i] = (idx < input.size()) ? input[idx] : 0.0f;
            }
            stft.analyze(frame.data());
            stft.synthesize(nullptr, block.data());
            for (uint32_t i = 0; i < config.hop_size; ++i) {
                const size_t idx = k * config.hop_size + i;
                if (idx < out.size()) out[idx] = block[i];
            }
        }
    };

    std::vector<float> first, second;
    run(first);
    stft.reset();
    run(second);

    ASSERT_EQ(first.size(), second.size());
    for (size_t i = 0; i < first.size(); ++i) {
        EXPECT_FLOAT_EQ(first[i], second[i]) << "index " << i;
    }
}

TEST(StftTest, RejectsInvalidConfig) {
    EXPECT_THROW(Stft(Stft::Config{300, 160}), std::invalid_argument);
    EXPECT_THROW(Stft(Stft::Config{512, 0}), std::invalid_argument);
    EXPECT_THROW(Stft(Stft::Config{512, 512}), std::invalid_argument);  // hop 必须 < 窗长
}

} // namespace
} // namespace nevo
