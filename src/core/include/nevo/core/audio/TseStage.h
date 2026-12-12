#pragma once
/**
 * @file TseStage.h
 * @brief TSE 在 48kHz 编码链上的接入层
 *
 * TseProcessor 只在 16kHz 工作（模型按 16kHz 训练），而编码链固定 48kHz。
 * 本类负责两侧采样率转换和帧对齐，让 AudioEngine 只需要「进 960 出 960」：
 *
 *   48k ─FIR 抽取(÷3)─> 16k ─TseProcessor(20ms)─> 16k ─FIR 插值(×3)─> 48k
 *
 * 采样率转换用 49 抽头 Kaiser 窗低通（截止 7.2kHz，过渡带到 8.8kHz），
 * 抽取/插值各 24 样本群延迟，合计 48 样本 @48kHz（1ms）。
 * 加上 TSE 的 20ms，本类的固定延迟为 latencySamples() = 1008（21ms）。
 *
 * 关闭（disable）时直接 memcpy 直通、延迟归零；开启/关闭只在
 * 编码线程的帧边界生效，因此切换会带来一次 ≤21ms 的相位跳变（可闻但很短）。
 * 若要完全无缝，用 setBypass()（保持延迟不变，只关掩码与软闸）。
 */

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "nevo/core/audio/TseProcessor.h"

namespace nevo {

/// 48kHz 编码链上的 TSE 接入层
class TseStage {
public:
    struct Config {
        uint32_t input_rate = 48000;   ///< 只支持 48000（编码链固定值）
        bool enabled = false;          ///< false = 纯直通、零延迟
        TseProcessor::Config tse{};    ///< 16kHz 处理器的配置
    };

    TseStage();
    explicit TseStage(const Config& config,
                      TseMaskProvider* provider = nullptr);

    /// 处理 frames 个 48kHz 样本，输出同样 frames 个样本（可就地）
    /// @note frames 应为 960（20ms = hop×3）的整数倍。内部按 hop 突发产出，
    ///       亚 hop 的块长虽然不会崩，但会因中途补零而把整条流推移，
    ///       所以不要用不规则块长做逐样本一致性假设。编码链恒为 960。
    void process(const float* in, float* out, uint32_t frames);

    /// 开关。关闭时直通且延迟为 0，开启后恢复 21ms 延迟。
    /// @note 建议在帧边界调用（编码线程中每帧一次）
    void setEnabled(bool enabled);
    bool enabled() const { return enabled_.load(std::memory_order_relaxed); }

    /// 保持延迟不变地旁路 TSE（软闸全开、不调模型），用于「临时不要降噪」的场景
    void setBypass(bool bypass);
    bool bypass() const { return tse_.bypass(); }

    void setProvider(TseMaskProvider* provider) { tse_.setProvider(provider); }

    /// 固定延迟（48kHz 样本数）：关闭时 0，开启时 1008（21ms）
    uint32_t latencySamples() const { return enabled() ? kLatencySamples : 0; }

    uint32_t sampleRate() const { return config_.input_rate; }

    void reset();

    const TseProcessor::Stats& tseStats() const { return tse_.stats(); }
    const TseProcessor& processor() const { return tse_; }

    /// 48kHz 侧的固定延迟：抽取 24 + 插值 24 + TSE 1 hop(320@16k = 960@48k)
    static constexpr uint32_t kLatencySamples = 1008;
    /// 抽取/插值 FIR 的群延迟（48kHz 样本）
    static constexpr uint32_t kResamplerDelay = 24;
    /// FIR 抽头数
    static constexpr uint32_t kFirTaps = 49;

private:
    void resetState();
    void designFir();

    Config config_;
    std::atomic<bool> enabled_{false};

    /// 抽取 FIR 的输入历史（环形，kFirTaps 长）
    std::vector<float> dec_hist_;
    uint32_t dec_pos_ = 0;
    uint32_t dec_phase_ = 0;  ///< 每 3 个 48k 样本产出 1 个 16k 样本

    /// 插值 FIR 的输入历史
    std::vector<float> int_hist_;
    uint32_t int_pos_ = 0;

    /// 48k -> 16k 的中间缓冲（每 hop 320 样本）
    std::vector<float> in16_;
    uint32_t in16_fill_ = 0;

    /// 16k 处理后的输出缓冲（每 hop 320 样本）
    std::vector<float> out16_;

    /// 插值后待写出的 48k 样本
    std::vector<float> out48_;
    /// 已用「补零」提前输出的样本数：产出侧需要跳过同样多的旧样本，
    /// 否则零散块长下会把整条流往后推（曾导致块长相关，实测偏移 960 样本）
    uint32_t skip_pending_ = 0;

    std::vector<float> fir_;   ///< 49 抽头低通系数

    TseProcessor tse_;
};

} // namespace nevo