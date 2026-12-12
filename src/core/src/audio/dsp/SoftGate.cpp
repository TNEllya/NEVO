/**
 * @file SoftGate.cpp
 * @brief 残留干扰软闸实现
 */

#include "nevo/core/audio/dsp/SoftGate.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace nevo {
namespace {

constexpr float kMinDbfs = -120.0f;

float dbfsToAmp(float dbfs) {
    if (dbfs <= kMinDbfs) return 0.0f;
    return std::pow(10.0f, dbfs / 20.0f);
}

/// xorshift32：确定性白噪声，便于单测复现
inline uint32_t xorshift32(uint32_t& state) {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

/// 均匀分布 [-1, 1)
inline float nextNoise(uint32_t& state) {
    const uint32_t v = xorshift32(state);
    return static_cast<float>(v) / 2147483648.0f - 1.0f;
}

/// 一阶平滑系数：coef = 1 - exp(-1/(tau * fs))
float smoothingCoef(float tau_ms, uint32_t sample_rate) {
    if (tau_ms <= 0.0f || sample_rate == 0) return 1.0f;
    const float tau = tau_ms * 0.001f * static_cast<float>(sample_rate);
    return 1.0f - std::exp(-1.0f / tau);
}

} // namespace

SoftGate::SoftGate(const Config& config) {
    configure(config);
}

void SoftGate::configure(const Config& config) {
    config_ = config;
    if (config_.sample_rate == 0) {
        throw std::invalid_argument("SoftGate: sample_rate must be > 0");
    }
    if (config_.hop_size == 0) {
        throw std::invalid_argument("SoftGate: hop_size must be > 0");
    }
    if (config_.close_threshold > config_.open_threshold) {
        throw std::invalid_argument("SoftGate: close_threshold must be <= open_threshold");
    }

    attack_coef_ = smoothingCoef(config_.attack_ms, config_.sample_rate);
    release_coef_ = smoothingCoef(config_.release_ms, config_.sample_rate);

    gains_.assign(config_.hop_size, 0.0f);
    noise_.assign(config_.hop_size, 0.0f);
    reset();
}

void SoftGate::reset() {
    open_ = false;
    open_run_ = 0;
    hangover_ = 0;
    gain_ = config_.enabled ? config_.closed_gain : 1.0f;
    lp_state_ = 0.0f;
    floor_dbfs_ = config_.comfort_noise_dbfs;
    rng_ = config_.noise_seed;
    open_frames_ = 0;
    closed_frames_ = 0;
    std::fill(gains_.begin(), gains_.end(), gain_);
    std::fill(noise_.begin(), noise_.end(), 0.0f);
}

void SoftGate::updateNoiseFloor(float frame_rms_dbfs) {
    if (!config_.adaptive_comfort_noise) return;
    // 数字静音没有信息量：真静音房间底噪通常在 -90dBFS 以上，
    // 直接跟随 -120 会把舒适噪声拉到听不见，反而不自然
    if (frame_rms_dbfs < -100.0f) return;
    if (frame_rms_dbfs < floor_dbfs_) {
        floor_dbfs_ += 0.25f * (frame_rms_dbfs - floor_dbfs_);   // 掉下去跟得快
    } else {
        floor_dbfs_ += 0.002f * (frame_rms_dbfs - floor_dbfs_);  // 升上来慢（约 10s）
    }
    if (floor_dbfs_ < config_.noise_floor_min_dbfs) floor_dbfs_ = config_.noise_floor_min_dbfs;
    if (floor_dbfs_ > config_.noise_floor_max_dbfs) floor_dbfs_ = config_.noise_floor_max_dbfs;
}

float SoftGate::comfortNoiseDbfs() const {
    if (!config_.adaptive_comfort_noise) return config_.comfort_noise_dbfs;
    return floor_dbfs_ + config_.comfort_noise_offset_db;
}

float SoftGate::energyScore(float frame_rms_dbfs) const {
    const float range = config_.energy_open_dbfs - config_.energy_close_dbfs;
    if (range <= 0.0f) return frame_rms_dbfs >= config_.energy_open_dbfs ? 1.0f : 0.0f;
    const float s = (frame_rms_dbfs - config_.energy_close_dbfs) / range;
    return s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
}

void SoftGate::update(float frame_rms_dbfs, float verifier_score) {
    if (!config_.enabled) {
        open_ = true;
        gain_ = 1.0f;
        std::fill(gains_.begin(), gains_.end(), 1.0f);
        std::fill(noise_.begin(), noise_.end(), 0.0f);
        return;
    }

    float score = verifier_score;
    if (score < 0.0f) {
        score = energyScore(frame_rms_dbfs);
    }
    if (score > 1.0f) score = 1.0f;

    // ---- 状态机：双阈值 + 最短语音段 + hangover ----
    if (open_) {
        if (score < config_.close_threshold) {
            if (hangover_ > 0) {
                --hangover_;
            } else {
                open_ = false;
                open_run_ = 0;
            }
        } else {
            hangover_ = config_.hangover_frames;
        }
    } else {
        if (score >= config_.open_threshold) {
            if (++open_run_ >= config_.min_speech_frames) {
                open_ = true;
                open_run_ = 0;
                hangover_ = config_.hangover_frames;
            }
        } else {
            open_run_ = 0;
        }
    }

    // ---- 逐样本平滑增益 ----
    const float target = open_ ? 1.0f : config_.closed_gain;
    for (float& g : gains_) {
        const float coef = (target > gain_) ? attack_coef_ : release_coef_;
        gain_ += (target - gain_) * coef;
        g = gain_;
    }

    if (open_) {
        ++open_frames_;
    } else {
        ++closed_frames_;
    }

    // ---- 舒适噪声：只在关门/过渡期注入，避免对端听到绝对静音 ----
    if (!config_.comfort_noise) {
        std::fill(noise_.begin(), noise_.end(), 0.0f);
        return;
    }
    if (gain_ >= 0.999f) {
        std::fill(noise_.begin(), noise_.end(), 0.0f);
        return;
    }
    // 关门期间顺便估底噪：这一帧里只有噪声，是最干净的样本
    updateNoiseFloor(frame_rms_dbfs);
    const float amp = dbfsToAmp(comfortNoiseDbfs()) * (1.0f - gain_);
    for (float& v : noise_) {
        const float white = nextNoise(rng_);
        lp_state_ += 0.3f * (white - lp_state_);
        v = lp_state_ * amp;
    }
}

} // namespace nevo
