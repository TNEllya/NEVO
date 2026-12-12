#pragma once
/**
 * @file Fft.h
 * @brief 定长复数 FFT（radix-2，迭代就地实现，零外部依赖）
 *
 * 用途：目标说话人提取（TSE）前端 STFT / iSTFT。
 * src/core 不允许引入外部 DSP 库，因此这里自带一份最小实现：
 *   - 长度必须为 2 的幂（默认 512，对应 16kHz 下 32ms 窗）
 *   - 旋转因子与位反转表在构造时预计算，变换过程零分配
 *   - forward/inverse 均为 O(N log N)，且不抛异常
 *
 * 实时安全：forward()/inverse() 可在音频回调中调用（无分配、无锁）。
 * 线程安全：单个实例不可跨线程并发调用。
 */

#include <cstdint>
#include <vector>

namespace nevo {

class Fft {
public:
    /// @param size 变换长度，必须为 2 的幂且 >= 2
    explicit Fft(uint32_t size);

    uint32_t size() const { return size_; }

    /// 正变换（e^{-j2πkn/N}），结果就地写回 re/im
    void forward(float* re, float* im) const;

    /// 逆变换（e^{+j2πkn/N}），含 1/N 缩放，结果就地写回 re/im
    void inverse(float* re, float* im) const;

private:
    void transform(float* re, float* im, bool inverse) const;

    uint32_t size_ = 0;
    uint32_t levels_ = 0;              ///< log2(size_)
    std::vector<uint32_t> bitrev_;     ///< 位反转索引表
    std::vector<float> cos_table_;     ///< cos(2πk/N)，k ∈ [0, N/2)
    std::vector<float> sin_table_;     ///< sin(2πk/N)，k ∈ [0, N/2)
};

} // namespace nevo
