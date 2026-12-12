#pragma once
/**
 * @file Stft.h
 * @brief 流式短时傅里叶变换（STFT / iSTFT），带重叠相加与归一化
 *
 * 为 TSE 前端设计：
 *   - 16kHz 下默认 512 点窗（32ms）、320 点移（20ms），与 Opus 20ms 帧对齐
 *   - 分析窗与合成窗均为 sqrt-Hann，配合按相位的重叠归一化实现完美重构
 *   - 任意窗长/移长组合只要满足 0 < hop < fft_size 都能精确重构
 *     （不依赖 Hann 的 COLA 性质，归一化表按实际重叠求和）
 *
 * 使用协议（每帧一次）：
 *   1. analyze(frame)              // frame 长度 = fft_size，从帧起点开始
 *   2. 读取 spectrum() 交给模型
 *   3. synthesize(mask, out)       // out 长度 = hop_size
 *
 * 首帧特殊处理：第 0 帧时只有本帧覆盖输出块，需要单独的单帧归一化，
 * 否则流开头的 hop 个样本会被稳态归一化系数压小（经典 WOLA 起始伪影）。
 *
 * 实时安全：analyze()/synthesize() 无分配、无锁、不抛异常。
 */

#include <cstdint>
#include <vector>

#include "nevo/core/audio/dsp/Fft.h"

namespace nevo {

class Stft {
public:
    struct Config {
        uint32_t fft_size = 512;   ///< 窗长（2 的幂），16kHz 下 512 = 32ms
        uint32_t hop_size = 320;   ///< 帧移，16kHz 下 320 = 20ms
    };

    explicit Stft(const Config& config);

    void reset();

    uint32_t fftSize() const { return config_.fft_size; }
    uint32_t hopSize() const { return config_.hop_size; }
    /// 频点数（含 DC 与 Nyquist）
    uint32_t bins() const { return config_.fft_size / 2 + 1; }

    /// 处理一帧：加窗 + FFT，结果写入 spectrum()
    /// @param frame 长度必须为 fftSize()
    void analyze(const float* frame);

    /// 输入频谱（交错布局：[re0, im0, re1, im1, ...]，共 bins()*2 个 float）
    /// 仅在 analyze() 之后、synthesize() 之前有效
    const float* spectrum() const { return spectrum_.data(); }

    /// 施加复比掩码（CRM）并合成，输出 hopSize() 个样本
    /// @param mask 交错布局的复数掩码，长度 bins()*2；nullptr 表示恒等掩码
    /// @param out  输出缓冲，长度必须为 hopSize()
    void synthesize(const float* mask, float* out);

private:
    Config config_;
    Fft fft_;

    std::vector<float> window_;         ///< sqrt-Hann 窗（分析/合成共用）
    std::vector<float> norm_gain_;      ///< 稳态重叠归一化增益，长度 hop
    std::vector<float> norm_gain_first_;///< 首块单帧归一化增益，长度 hop
    std::vector<float> ola_;            ///< 重叠相加累加器，长度 fft_size
    std::vector<float> re_;             ///< FFT 实部工作区
    std::vector<float> im_;             ///< FFT 虚部工作区
    std::vector<float> spectrum_;       ///< 交错频谱，长度 bins*2

    uint32_t frame_index_ = 0;          ///< 已合成的帧数（用于首帧特殊归一化）
};

} // namespace nevo
