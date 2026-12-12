/**
 * @file Stft.cpp
 * @brief 流式 STFT / iSTFT 实现
 */

#include "nevo/core/audio/dsp/Stft.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace nevo {
namespace {

constexpr double kPi = 3.14159265358979323846;

/// 生成 sqrt-Hann 窗。
/// 使用 (n + 0.5) 的对称形式而非周期性形式：两端不为零，
/// 保证首块归一化 1/w^2 不会除零（w[0] ≈ 0.003）。
void buildWindow(std::vector<float>& window, uint32_t size) {
    window.resize(size);
    for (uint32_t n = 0; n < size; ++n) {
        const double phase =
            kPi * (static_cast<double>(n) + 0.5) / static_cast<double>(size);
        const double hann = std::sin(phase) * std::sin(phase);  // 0.5*(1-cos(2π(n+.5)/N))
        window[n] = static_cast<float>(std::sqrt(hann));
    }
}

} // namespace

Stft::Stft(const Config& config) : config_(config), fft_(config.fft_size) {
    if (config_.fft_size < 8 || (config_.fft_size & (config_.fft_size - 1)) != 0) {
        throw std::invalid_argument("Stft: fft_size must be a power of two >= 8");
    }
    if (config_.hop_size == 0 || config_.hop_size >= config_.fft_size) {
        // hop 必须小于窗长，否则会有样本完全不被任何帧覆盖，无法重构
        throw std::invalid_argument("Stft: hop_size must be in (0, fft_size)");
    }

    buildWindow(window_, config_.fft_size);

    // 稳态归一化：输出块第 i 个样本由帧 k, k-1, ... 叠加，
    // 参与帧的窗内偏移为 i + j*hop（j >= 0 且 < fft_size）。
    norm_gain_.resize(config_.hop_size);
    norm_gain_first_.resize(config_.hop_size);
    for (uint32_t i = 0; i < config_.hop_size; ++i) {
        double sum = 0.0;
        for (uint32_t k = i; k < config_.fft_size; k += config_.hop_size) {
            const double w = window_[k];
            sum += w * w;
        }
        norm_gain_[i] = static_cast<float>(1.0 / sum);

        // 首块只有第 0 帧覆盖，归一化即本帧自身的 w^2
        const double w0 = window_[i];
        norm_gain_first_[i] = static_cast<float>(1.0 / (w0 * w0));
    }

    ola_.assign(config_.fft_size, 0.0f);
    re_.assign(config_.fft_size, 0.0f);
    im_.assign(config_.fft_size, 0.0f);
    spectrum_.assign(static_cast<size_t>(bins()) * 2, 0.0f);
}

void Stft::reset() {
    std::fill(ola_.begin(), ola_.end(), 0.0f);
    std::fill(re_.begin(), re_.end(), 0.0f);
    std::fill(im_.begin(), im_.end(), 0.0f);
    std::fill(spectrum_.begin(), spectrum_.end(), 0.0f);
    frame_index_ = 0;
}

void Stft::analyze(const float* frame) {
    const uint32_t n = config_.fft_size;
    for (uint32_t i = 0; i < n; ++i) {
        re_[i] = frame[i] * window_[i];
        im_[i] = 0.0f;
    }
    fft_.forward(re_.data(), im_.data());

    const uint32_t b = bins();
    for (uint32_t k = 0; k < b; ++k) {
        spectrum_[static_cast<size_t>(k) * 2] = re_[k];
        spectrum_[static_cast<size_t>(k) * 2 + 1] = im_[k];
    }
}

void Stft::synthesize(const float* mask, float* out) {
    const uint32_t n = config_.fft_size;
    const uint32_t b = bins();

    if (mask != nullptr) {
        for (uint32_t k = 0; k < b; ++k) {
            const float mr = mask[static_cast<size_t>(k) * 2];
            const float mi = mask[static_cast<size_t>(k) * 2 + 1];
            const float xr = spectrum_[static_cast<size_t>(k) * 2];
            const float xi = spectrum_[static_cast<size_t>(k) * 2 + 1];
            re_[k] = xr * mr - xi * mi;
            im_[k] = xr * mi + xi * mr;
        }
    } else {
        for (uint32_t k = 0; k < b; ++k) {
            re_[k] = spectrum_[static_cast<size_t>(k) * 2];
            im_[k] = spectrum_[static_cast<size_t>(k) * 2 + 1];
        }
    }

    // 实信号要求共轭对称：DC 与 Nyquist 的虚部必须为 0，负频率由正频率镜像。
    // 复数掩码会破坏对称性，这里强制恢复，保证输出为实数。
    im_[0] = 0.0f;
    im_[b - 1] = 0.0f;
    for (uint32_t k = 1; k < b - 1; ++k) {
        re_[n - k] = re_[k];
        im_[n - k] = -im_[k];
    }

    fft_.inverse(re_.data(), im_.data());

    // 加合成窗后重叠相加
    for (uint32_t i = 0; i < n; ++i) {
        ola_[i] += re_[i] * window_[i];
    }

    // 归一化并取出前 hop 个样本
    const float* gain = (frame_index_ == 0) ? norm_gain_first_.data() : norm_gain_.data();
    for (uint32_t i = 0; i < config_.hop_size; ++i) {
        out[i] = ola_[i] * gain[i];
    }

    // 累加器左移一个 hop（下一帧从 hop 处开始叠加）
    const uint32_t remain = n - config_.hop_size;
    std::memmove(ola_.data(), ola_.data() + config_.hop_size,
                 static_cast<size_t>(remain) * sizeof(float));
    std::memset(ola_.data() + remain, 0, static_cast<size_t>(config_.hop_size) * sizeof(float));

    ++frame_index_;
}

} // namespace nevo
