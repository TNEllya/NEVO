/**
 * @file Fft.cpp
 * @brief radix-2 复数 FFT 实现
 *
 * 采用标准的迭代式 Cooley-Tukey：先按位反转重排，再逐级蝶形。
 * 相比递归实现无函数调用开销，且在实时线程中可安全调用。
 */

#include "nevo/core/audio/dsp/Fft.h"

#include <cmath>
#include <stdexcept>

namespace nevo {
namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

} // namespace

Fft::Fft(uint32_t size) : size_(size) {
    if (size < 2 || (size & (size - 1)) != 0) {
        throw std::invalid_argument("Fft: size must be a power of two >= 2");
    }

    // levels_ = log2(size_)
    uint32_t n = size;
    while (n > 1) {
        n >>= 1;
        ++levels_;
    }

    // 位反转索引表：bitrev_[i] = i 的 levels_ 位反转
    bitrev_.resize(size);
    for (uint32_t i = 0; i < size; ++i) {
        uint32_t r = 0;
        for (uint32_t b = 0; b < levels_; ++b) {
            r |= ((i >> b) & 1u) << (levels_ - 1 - b);
        }
        bitrev_[i] = r;
    }

    // 旋转因子表（半周期即可，蝶形中对称复用）
    const uint32_t half = size / 2;
    cos_table_.resize(half);
    sin_table_.resize(half);
    for (uint32_t k = 0; k < half; ++k) {
        const double angle = kTwoPi * static_cast<double>(k) / static_cast<double>(size);
        cos_table_[k] = static_cast<float>(std::cos(angle));
        sin_table_[k] = static_cast<float>(std::sin(angle));
    }
}

void Fft::transform(float* re, float* im, bool inverse) const {
    // 1) 位反转重排
    for (uint32_t i = 0; i < size_; ++i) {
        const uint32_t j = bitrev_[i];
        if (j > i) {
            const float tr = re[i];
            re[i] = re[j];
            re[j] = tr;
            const float ti = im[i];
            im[i] = im[j];
            im[j] = ti;
        }
    }

    // 2) 逐级蝶形
    for (uint32_t len = 2; len <= size_; len <<= 1) {
        const uint32_t half = len >> 1;
        const uint32_t step = size_ / len;
        for (uint32_t base = 0; base < size_; base += len) {
            uint32_t k = 0;
            for (uint32_t j = 0; j < half; ++j, k += step) {
                const float wr = cos_table_[k];
                // 正变换使用 -sin；逆变换使用 +sin
                const float wi = inverse ? sin_table_[k] : -sin_table_[k];

                const uint32_t a = base + j;
                const uint32_t b = a + half;
                const float tr = re[b] * wr - im[b] * wi;
                const float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }

    if (inverse) {
        const float scale = 1.0f / static_cast<float>(size_);
        for (uint32_t i = 0; i < size_; ++i) {
            re[i] *= scale;
            im[i] *= scale;
        }
    }
}

void Fft::forward(float* re, float* im) const {
    transform(re, im, false);
}

void Fft::inverse(float* re, float* im) const {
    transform(re, im, true);
}

} // namespace nevo
