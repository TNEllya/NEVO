#pragma once
/**
 * @file SoftGate.h
 * @brief 残留干扰软闸（TSE 之后的兜底门控）
 *
 * 为什么需要：TSE 只能把干扰人声压到 -12~-18dB，机主停顿时仍有残余。
 * 软闸在「目标说话人不在说话」时把输出压到 -34dB 以下，并注入舒适噪声，
 * 避免对端听到「一片死寂 + 突然出现的呼吸声」。
 *
 * 输入是逐帧的目标说话人置信度：
 *   - 生产环境：由 TSE 输出上的声纹验证器给出（192 维嵌入余弦 -> [0,1]）
 *   - M1 骨架：未接模型时退化为能量判据（verifier_score < 0）
 *
 * 双阈值 + 滞回 + 最短语音段 + hangover，避免字间停顿被切碎（产生「电报音」）。
 *
 * 实时安全：update() 无分配、无锁、不抛异常；configure() 会分配。
 */

#include <cstdint>
#include <vector>

namespace nevo {

class SoftGate {
public:
    struct Config {
        uint32_t sample_rate = 16000;
        uint32_t hop_size = 320;          ///< 每帧样本数（20ms@16k）

        bool enabled = true;

        // 双阈值滞回：高于 open 才开，低于 close 才开始关门
        float open_threshold = 0.55f;
        float close_threshold = 0.30f;
        uint32_t min_speech_frames = 3;   ///< 连续多少帧达标才开门（防爆音）
        uint32_t hangover_frames = 8;     ///< 关门前的保持帧数（160ms）

        float closed_gain = 0.02f;        ///< 关门后的残留增益（-34dB）
        float attack_ms = 5.0f;           ///< 开门时间常数
        float release_ms = 80.0f;         ///< 关门时间常数

        bool comfort_noise = true;
        float comfort_noise_dbfs = -60.0f;
        uint32_t noise_seed = 0x12345678u;

        /// 舒适噪声跟随实测底噪（关着门的时候才估），避免安静房间里注入比底噪更响的「嘶」
        bool adaptive_comfort_noise = true;
        float noise_floor_min_dbfs = -80.0f;   ///< 估出来的底噪下限
        float noise_floor_max_dbfs = -30.0f;   ///< 上限（再吵的房间也不该灌这么响）
        float comfort_noise_offset_db = -3.0f; ///< 比实测底噪再低 3dB

        // 能量回退判据（仅在未接入声纹验证器时使用）
        float energy_open_dbfs = -45.0f;
        float energy_close_dbfs = -55.0f;
    };

    SoftGate() : SoftGate(Config{}) {}
    explicit SoftGate(const Config& config);

    /// 重新配置（会分配，非实时线程调用）
    void configure(const Config& config);
    const Config& config() const { return config_; }

    void reset();

    /// 每帧更新一次状态机
    /// @param frame_rms_dbfs 当前帧（TSE 输出）RMS，单位 dBFS
    /// @param verifier_score 目标说话人得分 [0,1]；传负值表示使用能量回退
    void update(float frame_rms_dbfs, float verifier_score = -1.0f);

    /// 逐样本增益，长度 hopSize()
    const float* gains() const { return gains_.data(); }

    /// 逐样本舒适噪声，长度 hopSize()；未启用时全 0
    const float* comfortNoise() const { return noise_.data(); }

    bool isOpen() const { return open_; }

    /// 当前帧结束时的增益（调试/统计用）
    float currentGain() const { return gain_; }

    /// 累计开/关门帧数（调试/统计用）
    uint64_t openFrames() const { return open_frames_; }
    uint64_t closedFrames() const { return closed_frames_; }

    /// 当前估到的底噪（dBFS），同时也是舒适噪声的注入电平依据
    float noiseFloorDbfs() const { return floor_dbfs_; }

private:
    /// 把帧 RMS(dBFS) 映射为 [0,1] 得分
    float energyScore(float frame_rms_dbfs) const;

    /// 关门期间用最小值跟踪更新底噪估计
    void updateNoiseFloor(float frame_rms_dbfs);

    /// 舒适噪声的实际注入电平（dBFS）
    float comfortNoiseDbfs() const;

    Config config_;
    std::vector<float> gains_;
    std::vector<float> noise_;

    bool open_ = false;
    uint32_t open_run_ = 0;      ///< 连续达标帧数
    uint32_t hangover_ = 0;      ///< 剩余保持帧数
    float gain_ = 0.0f;          ///< 逐样本平滑状态
    float attack_coef_ = 0.0f;
    float release_coef_ = 0.0f;
    float lp_state_ = 0.0f;      ///< 噪声低通状态
    float floor_dbfs_ = -60.0f;  ///< 实测底噪估计（最小值跟踪）
    uint32_t rng_ = 0x12345678u;

    uint64_t open_frames_ = 0;
    uint64_t closed_frames_ = 0;
};

} // namespace nevo
