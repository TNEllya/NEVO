#pragma once
/**
 * @file TseProcessor.h
 * @brief 目标说话人提取（TSE）处理器的纯逻辑骨架
 *
 * 定位：这是整条「只收录机主声音」链路里唯一需要跨平台共享的 DSP 部分，
 * 不依赖任何推理框架。模型（ONNX）通过 TseMaskProvider 注入，M1 阶段为空实现，
 * 因此本类现在就能编译、能测、能在两端跑通（恒等掩码 = 直通）。
 *
 * 数据流（16kHz 单声道）：
 *   麦克风 -> AEC(平台侧) -> 48k->16k(平台侧) -> [本类] -> 16k->48k(平台侧) -> Opus
 *
 * 本类内部：
 *   输入环形缓冲 -> 分帧(32ms/20ms) -> STFT -> 模型掩码(CRM) -> iSTFT/OLA
 *                -> 残留软闸(SoftGate) -> 输出
 *
 * 延迟：固定 hopSize() 个样本（16kHz 下 20ms），流开始时输出 hop 个静音。
 *   末尾同样有 hop 个样本不会输出（实时通话无需处理；离线评估时末尾补零即可）。
 *
 * 实时安全：process() 无分配、无锁、不抛异常（构造/配置阶段除外）。
 */

#include <cstdint>
#include <vector>

#include "nevo/core/audio/dsp/SoftGate.h"
#include "nevo/core/audio/dsp/Stft.h"

namespace nevo {

/// TSE 掩码估计后端接口
///
/// M2 由 ONNX Runtime 实现（输入：混合谱 + 机主嵌入；输出：复比掩码）。
/// 约定：estimate() 失败时返回 false，处理器回退到恒等掩码并记入统计，
/// 保证模型异常不会导致断音。
class TseMaskProvider {
public:
    virtual ~TseMaskProvider() = default;

    /// 重置内部状态（换设备/重注册时调用）
    virtual void reset() {}

    /// 设置机主声纹嵌入（后端不支持时返回 false）
    /// @param embedding 嵌入向量，dim 维（M2 为 192）
    virtual bool setEmbedding(const float* embedding, uint32_t dim) {
        (void)embedding;
        (void)dim;
        return false;
    }

    /// 估计一帧的复比掩码
    /// @param spectrum 输入频谱，交错布局 [re,im,...]，长度 bins*2
    /// @param bins     频点数（fft_size/2 + 1）
    /// @param mask     输出掩码，交错布局，长度 bins*2；恒等掩码为 (1,0)
    /// @return true=成功；false=放弃本帧
    virtual bool estimate(const float* spectrum, uint32_t bins, float* mask) = 0;
};

/// 目标说话人提取处理器
class TseProcessor {
public:
    struct Config {
        uint32_t sample_rate = 16000;  ///< 只支持 TSE 工作采样率 16kHz
        uint32_t fft_size = 512;       ///< 32ms 窗
        uint32_t hop_size = 320;       ///< 20ms 帧移，与 Opus 帧对齐
        bool bypass = false;           ///< true=关闭功能（仍走 STFT，延迟不变，切换无爆音）
        SoftGate::Config gate{};
    };

    struct Stats {
        uint64_t frames = 0;          ///< 已处理帧数
        uint64_t blocks = 0;          ///< 已输出块数
        uint64_t bypass_blocks = 0;   ///< 旁路块数
        uint64_t mask_failures = 0;   ///< 模型失败回退次数
        uint64_t gate_open_blocks = 0;///< 软闸开启块数
        float peak_input = 0.0f;      ///< 输入峰值绝对值
        float peak_output = 0.0f;     ///< 输出峰值绝对值
    };

    // 分开写默认构造，而不是 `= Config{}`：GCC 在类内默认实参里求值嵌套类的
    // NSDMI 时要求外层类已完整（MSVC 放宽），Linux 构建会直接报错。
    TseProcessor();
    explicit TseProcessor(const Config& config,
                          TseMaskProvider* provider = nullptr);

    /// 处理 frames 个样本，输出同样 frames 个样本
    /// 输入输出可为同一缓冲区（就地处理）
    /// @note frames 应为 hopSize() 的整数倍（与 20ms 帧对齐）；非整数倍时
    ///       尾部不足一帧的样本会推迟到下次调用，本次对应输出补零。
    void process(const float* in, float* out, uint32_t frames);

    /// 固定算法延迟（样本数）。默认配置下为 1 个 hop（16kHz 下 20ms）
    uint32_t latencySamples() const { return latency_; }

    uint32_t sampleRate() const { return config_.sample_rate; }
    uint32_t hopSize() const { return config_.hop_size; }
    uint32_t fftSize() const { return config_.fft_size; }
    const Config& config() const { return config_; }

    /// 开关功能。旁路时不调用模型、软闸全开，但延迟保持不变。
    void setBypass(bool bypass);
    bool bypass() const { return config_.bypass; }

    /// 替换模型后端（nullptr = 恒等掩码）
    void setProvider(TseMaskProvider* provider);

    /// 清空内部状态（换设备、重注册、切换说话人时调用，非实时线程）
    void reset();

    const Stats& stats() const { return stats_; }
    const SoftGate& gate() const { return gate_; }

private:
    void processHop();
    void processFrame(uint64_t frame_index);
    void gatherFrame(uint64_t start, float* frame) const;
    float applyGateAndNoise(float* block);

    static uint32_t nextPow2(uint32_t v);

    Config config_;
    Stft stft_;
    SoftGate gate_;
    TseMaskProvider* provider_ = nullptr;

    std::vector<float> ring_;      ///< 输入环形缓冲
    uint32_t ring_mask_ = 0;
    uint64_t seen_ = 0;            ///< 累计输入样本数

    std::vector<float> in_fifo_;   ///< 不足一帧的输入暂存
    uint32_t in_fill_ = 0;

    std::vector<float> frame_buf_; ///< 一帧时域样本
    std::vector<float> mask_;      ///< 掩码工作区
    std::vector<float> block_;     ///< 一帧输出

    std::vector<float> outq_;      ///< 输出 FIFO（环形）
    uint32_t outq_head_ = 0;
    uint32_t outq_size_ = 0;
    uint32_t outq_mask_ = 0;

    uint32_t latency_ = 0;        ///< 预热长度 = 固定算法延迟（样本）
    uint64_t frame_index_ = 0;    ///< 下一个待处理帧
    uint64_t emitted_ = 0;        ///< 已写出样本数

    Stats stats_;
};

} // namespace nevo
