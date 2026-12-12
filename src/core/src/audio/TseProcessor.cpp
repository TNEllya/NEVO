/**
 * @file TseProcessor.cpp
 * @brief TSE 处理器骨架实现（不含模型，可直通/接任意 TseMaskProvider）
 */

#include "nevo/core/audio/TseProcessor.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace nevo {
namespace {

/// 把处理器配置里的采样率/帧长同步给软闸，避免调用方漏填
SoftGate::Config makeGateConfig(const TseProcessor::Config& config) {
    SoftGate::Config gate = config.gate;
    gate.sample_rate = config.sample_rate;
    gate.hop_size = config.hop_size;
    return gate;
}

} // namespace

TseProcessor::TseProcessor() : TseProcessor(Config{}) {}

TseProcessor::TseProcessor(const Config& config, TseMaskProvider* provider)
    : config_(config),
      stft_(Stft::Config{config.fft_size, config.hop_size}),
      gate_(makeGateConfig(config)),
      provider_(provider) {
    if (config_.sample_rate == 0) {
        throw std::invalid_argument("TseProcessor: sample_rate must be > 0");
    }

    // 帧需要跨 N 个样本，块 k 在输入累计到 k*hop + fft_size 时才能算完，
    // 因此预热长度取 ceil((N - hop)/hop) 个 hop。默认 512/320 时正好是 1 个 hop。
    const uint32_t hops_ahead =
        std::max<uint32_t>(1, (config_.fft_size - config_.hop_size + config_.hop_size - 1) /
                                  config_.hop_size);
    latency_ = hops_ahead * config_.hop_size;

    // 环形缓冲需容纳一帧加上一次追加
    const uint32_t ring_cap = nextPow2(config_.fft_size + config_.hop_size + 1);
    ring_.assign(ring_cap, 0.0f);
    ring_mask_ = ring_cap - 1;

    in_fifo_.assign(config_.hop_size, 0.0f);
    frame_buf_.assign(config_.fft_size, 0.0f);
    block_.assign(config_.hop_size, 0.0f);
    mask_.assign(static_cast<size_t>(stft_.bins()) * 2, 0.0f);

    // 输出 FIFO 容量：稳态只占 latency，留出一次 hop 的余量
    outq_.assign(nextPow2(latency_ + 2 * config_.hop_size), 0.0f);
    outq_mask_ = static_cast<uint32_t>(outq_.size()) - 1;

    reset();
}

uint32_t TseProcessor::nextPow2(uint32_t v) {
    uint32_t p = 1;
    while (p < v) p <<= 1;
    return p;
}

void TseProcessor::setProvider(TseMaskProvider* provider) {
    provider_ = provider;
    if (provider_ != nullptr) {
        provider_->reset();
    }
}

void TseProcessor::setBypass(bool bypass) {
    if (config_.bypass == bypass) return;
    config_.bypass = bypass;
    // 重新开启时软闸从关闭态平滑淡入，避免输出突变
    gate_.reset();
}

void TseProcessor::reset() {
    stft_.reset();
    gate_.reset();
    std::fill(ring_.begin(), ring_.end(), 0.0f);
    std::fill(in_fifo_.begin(), in_fifo_.end(), 0.0f);
    std::fill(frame_buf_.begin(), frame_buf_.end(), 0.0f);
    std::fill(block_.begin(), block_.end(), 0.0f);
    std::fill(mask_.begin(), mask_.end(), 0.0f);
    in_fill_ = 0;
    seen_ = 0;
    frame_index_ = 0;
    emitted_ = 0;
    stats_ = Stats{};

    // 预热：先垫 latency_ 个静音，保证每次调用都能凑满一帧输出
    std::fill(outq_.begin(), outq_.end(), 0.0f);
    outq_head_ = 0;
    outq_size_ = latency_;
    if (provider_ != nullptr) provider_->reset();
}

void TseProcessor::process(const float* in, float* out, uint32_t frames) {
    if (frames == 0) return;

    uint32_t written = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        const float v = in[i];
        const float a = std::fabs(v);
        if (a > stats_.peak_input) stats_.peak_input = a;
        in_fifo_[in_fill_++] = v;
        if (in_fill_ == config_.hop_size) {
            in_fill_ = 0;
            processHop();
            // 每凑满一帧就立刻把可用的输出搬到 out，避免大块调用时 FIFO 堆积
            while (written < frames && outq_size_ > 0) {
                out[written++] = outq_[outq_head_];
                outq_head_ = (outq_head_ + 1) & outq_mask_;
                --outq_size_;
                ++emitted_;
            }
        }
    }

    while (written < frames && outq_size_ > 0) {
        out[written++] = outq_[outq_head_];
        outq_head_ = (outq_head_ + 1) & outq_mask_;
        --outq_size_;
        ++emitted_;
    }
    // 输入不足一帧（调用方未按 20ms 对齐）时补零：对应样本还没进到流水线，
    // 推迟到下次调用输出，不会丢样（in_fifo_ 跨调用保留）。
    if (written < frames) {
        std::fill(out + written, out + frames, 0.0f);
    }
}

void TseProcessor::processHop() {
    for (uint32_t i = 0; i < config_.hop_size; ++i) {
        ring_[(seen_ + i) & ring_mask_] = in_fifo_[i];
    }
    seen_ += config_.hop_size;

    while (frame_index_ * config_.hop_size + config_.fft_size <= seen_) {
        processFrame(frame_index_);
        ++frame_index_;
    }
}

void TseProcessor::processFrame(uint64_t frame_index) {
    gatherFrame(frame_index * config_.hop_size, frame_buf_.data());
    stft_.analyze(frame_buf_.data());

    bool have_mask = false;
    if (!config_.bypass && provider_ != nullptr) {
        have_mask = provider_->estimate(stft_.spectrum(), stft_.bins(), mask_.data());
        if (!have_mask) ++stats_.mask_failures;
    }

    stft_.synthesize(have_mask ? mask_.data() : nullptr, block_.data());

    ++stats_.frames;

    if (config_.bypass) {
        ++stats_.bypass_blocks;
    } else {
        // TSE 之后的帧能量：给软闸做能量回退，也是统计口径
        float sum = 0.0f;
        for (uint32_t i = 0; i < config_.hop_size; ++i) {
            sum += block_[i] * block_[i];
        }
        const float rms = std::sqrt(sum / static_cast<float>(config_.hop_size));
        const float dbfs = 20.0f * std::log10(rms + 1e-9f);
        gate_.update(dbfs);

        const float* gains = gate_.gains();
        const float* noise = gate_.comfortNoise();
        for (uint32_t i = 0; i < config_.hop_size; ++i) {
            block_[i] = block_[i] * gains[i] + noise[i];
        }
        if (gate_.isOpen()) ++stats_.gate_open_blocks;
    }

    for (uint32_t i = 0; i < config_.hop_size; ++i) {
        const float a = std::fabs(block_[i]);
        if (a > stats_.peak_output) stats_.peak_output = a;
    }

    // 写入输出 FIFO（容量 4*hop，稳态只需 1*hop）
    for (uint32_t i = 0; i < config_.hop_size; ++i) {
        outq_[(outq_head_ + outq_size_) & outq_mask_] = block_[i];
        ++outq_size_;
    }
    ++stats_.blocks;
}

void TseProcessor::gatherFrame(uint64_t start, float* frame) const {
    for (uint32_t i = 0; i < config_.fft_size; ++i) {
        frame[i] = ring_[static_cast<uint32_t>((start + i) & ring_mask_)];
    }
}

} // namespace nevo
