#include "nevo/core/audio/TseStage.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nevo {
namespace {

/// 零阶修正贝塞尔函数 I0（Kaiser 窗用）
double besselI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    const double half_x_sq = 0.25 * x * x;
    for (int k = 1; k < 40; ++k) {
        term *= half_x_sq / (static_cast<double>(k) * k);
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}

} // namespace

TseStage::TseStage() : TseStage(Config{}) {}

TseStage::TseStage(const Config& config, TseMaskProvider* provider)
    : config_(config),
      enabled_(config.enabled),
      dec_hist_(kFirTaps, 0.0f),
      int_hist_(kFirTaps, 0.0f),
      in16_(config.tse.hop_size, 0.0f),
      out16_(config.tse.hop_size, 0.0f),
      fir_(kFirTaps, 0.0f),
      tse_(config.tse, provider) {
    if (config_.input_rate != 48000) {
        // 编码链固定 48kHz；其它采样率由调用方先重采样
        config_.input_rate = 48000;
    }
    out48_.reserve(4096);
    designFir();
}

void TseStage::designFir() {
    constexpr double kPi = 3.14159265358979323846;
    const double fs = static_cast<double>(config_.input_rate);
    const double fc = 7200.0;               // 通带边沿（16kHz Nyquist 的一半略下）
    const double wc = 2.0 * kPi * fc / fs;  // 归一化角频率
    const uint32_t m = (kFirTaps - 1) / 2;  // 24
    const double beta = 8.0;
    const double denom = besselI0(beta);

    double sum = 0.0;
    for (uint32_t k = 0; k < kFirTaps; ++k) {
        const double n = static_cast<double>(k) - static_cast<double>(m);
        double sinc = (std::abs(n) < 1e-9) ? wc / kPi : std::sin(wc * n) / (kPi * n);
        const double r = (2.0 * static_cast<double>(k)) / static_cast<double>(kFirTaps - 1) - 1.0;
        const double window = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / denom;
        fir_[k] = static_cast<float>(sinc * window);
        sum += fir_[k];
    }
    // 归一化直流增益为 1
    if (sum != 0.0) {
        for (auto& c : fir_) c = static_cast<float>(c / sum);
    }
}

void TseStage::resetState() {
    std::fill(dec_hist_.begin(), dec_hist_.end(), 0.0f);
    std::fill(int_hist_.begin(), int_hist_.end(), 0.0f);
    std::fill(in16_.begin(), in16_.end(), 0.0f);
    std::fill(out16_.begin(), out16_.end(), 0.0f);
    dec_pos_ = 0;
    dec_phase_ = 0;
    int_pos_ = 0;
    in16_fill_ = 0;
    out48_.clear();
    skip_pending_ = 0;
    tse_.reset();
}

void TseStage::reset() { resetState(); }

void TseStage::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    // 切换时清状态，避免把上一次的尾音/延迟带进来
    resetState();
}

void TseStage::setBypass(bool bypass) { tse_.setBypass(bypass); }

void TseStage::process(const float* in, float* out, uint32_t frames) {
    if (!enabled_) {
        if (out != in) std::memcpy(out, in, sizeof(float) * frames);
        return;
    }
    if (frames == 0) return;

    const uint32_t hop = static_cast<uint32_t>(in16_.size());

    // 1) 48k -> 16k：逐样本推进抽取 FIR，每 3 个样本出一个
    for (uint32_t i = 0; i < frames; ++i) {
        dec_hist_[dec_pos_] = in[i];
        if (++dec_pos_ == kFirTaps) dec_pos_ = 0;

        if (++dec_phase_ < 3) continue;
        dec_phase_ = 0;

        float acc = 0.0f;
        uint32_t idx = dec_pos_;
        for (uint32_t k = kFirTaps; k-- > 0;) {
            acc += fir_[k] * dec_hist_[idx];
            if (++idx == kFirTaps) idx = 0;
        }
        in16_[in16_fill_++] = acc;

        // 2) 凑满一个 hop 就过一次 TSE，并立刻插值回 48k
        if (in16_fill_ == hop) {
            tse_.process(in16_.data(), out16_.data(), hop);
            in16_fill_ = 0;

            for (uint32_t s = 0; s < hop; ++s) {
                // 3 倍零插值：一次推 3 个样本进 FIR
                const float v = out16_[s];
                for (uint32_t j = 0; j < 3; ++j) {
                    int_hist_[int_pos_] = (j == 0) ? v * 3.0f : 0.0f;
                    if (++int_pos_ == kFirTaps) int_pos_ = 0;

                    float acc48 = 0.0f;
                    uint32_t idx2 = int_pos_;
                    for (uint32_t k = kFirTaps; k-- > 0;) {
                        acc48 += fir_[k] * int_hist_[idx2];
                        if (++idx2 == kFirTaps) idx2 = 0;
                    }
                    if (skip_pending_ > 0) {
                        --skip_pending_;  // 这段早就以「补零」形式输出过了
                    } else {
                        out48_.push_back(acc48);
                    }
                }
            }
        }
    }

    // 3) 输出：可用多少给多少，不足补零（流开始时的预热区）
    const uint32_t n = std::min<uint32_t>(frames, static_cast<uint32_t>(out48_.size()));
    if (n > 0) {
        std::memcpy(out, out48_.data(), sizeof(float) * n);
        out48_.erase(out48_.begin(), out48_.begin() + n);
    }
    if (n < frames) {
        std::memset(out + n, 0, sizeof(float) * (frames - n));
        // 这次多输出的 n 不足由「补零」顶上，产出侧之后要丢弃同样多的旧样本
        skip_pending_ += (frames - n);
    }
}

} // namespace nevo
