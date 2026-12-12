#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_PORTABLESSE_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_PORTABLESSE_HPP

#include "SceTypes.hpp"

#include <cstdint>
#include <cstring>

#if !defined(__x86_64__) || defined(APS5_PORTABLE_SSE_TEST)

#if defined(APS5_PORTABLE_SSE_TEST)
namespace PortableSse {
#endif

#if defined(APS5_PORTABLE_SSE_TEST)
typedef float __m128 __attribute__((__vector_size__(16), __aligned__(16)));
#endif
typedef double __m128d __attribute__((__vector_size__(16), __aligned__(16)));

template<typename TBits, typename TVector>
inline TBits SseBits(const TVector& value, int index) {
    TBits bits;
    std::memcpy(&bits, reinterpret_cast<const unsigned char*>(&value) + index * sizeof(TBits), sizeof(bits));
    return bits;
}

template<typename TBits, typename TVector>
inline void SetSseBits(TVector& value, int index, TBits bits) {
    std::memcpy(reinterpret_cast<unsigned char*>(&value) + index * sizeof(TBits), &bits, sizeof(bits));
}

#ifndef _MM_SHUFFLE
#define _MM_SHUFFLE(z, y, x, w) (((z) << 6) | ((y) << 4) | ((x) << 2) | (w))
#endif

inline float SseLane(const __m128& value, int index) { return SseBits<float>(value, index); }
inline double SseLane(const __m128d& value, int index) { return SseBits<double>(value, index); }
inline void SetSseLane(__m128& value, int index, float lane) { SetSseBits<float>(value, index, lane); }
inline void SetSseLane(__m128d& value, int index, double lane) { SetSseBits<double>(value, index, lane); }

inline __m128 _mm_set_ss(float value) {
    __m128 result = {};
    SetSseLane(result, 0, value);
    return result;
}

inline __m128d _mm_set_sd(double value) {
    __m128d result = {};
    SetSseLane(result, 0, value);
    return result;
}

inline __m128 _mm_load_ss(const float* address) {
    float value;
    std::memcpy(&value, address, sizeof(value));
    return _mm_set_ss(value);
}

inline __m128d _mm_load_sd(const double* address) {
    double value;
    std::memcpy(&value, address, sizeof(value));
    return _mm_set_sd(value);
}

inline __m128 _mm_loadu_ps(const float* address) {
    __m128 result;
    std::memcpy(&result, address, sizeof(result));
    return result;
}

inline __m128d _mm_loadu_pd(const double* address) {
    __m128d result;
    std::memcpy(&result, address, sizeof(result));
    return result;
}

inline float _mm_cvtss_f32(__m128 value) { return SseLane(value, 0); }
inline double _mm_cvtsd_f64(__m128d value) { return SseLane(value, 0); }

inline __m128 _mm_min_ps(__m128 first, __m128 second) {
    __m128 result;
    for (int index = 0; index < 4; ++index) SetSseLane(result, index, SseLane(first, index) < SseLane(second, index) ? SseLane(first, index) : SseLane(second, index));
    return result;
}

inline __m128 _mm_max_ps(__m128 first, __m128 second) {
    __m128 result;
    for (int index = 0; index < 4; ++index) SetSseLane(result, index, SseLane(first, index) > SseLane(second, index) ? SseLane(first, index) : SseLane(second, index));
    return result;
}

inline __m128d _mm_min_pd(__m128d first, __m128d second) {
    __m128d result;
    for (int index = 0; index < 2; ++index) SetSseLane(result, index, SseLane(first, index) < SseLane(second, index) ? SseLane(first, index) : SseLane(second, index));
    return result;
}

inline __m128d _mm_max_pd(__m128d first, __m128d second) {
    __m128d result;
    for (int index = 0; index < 2; ++index) SetSseLane(result, index, SseLane(first, index) > SseLane(second, index) ? SseLane(first, index) : SseLane(second, index));
    return result;
}

inline __m128 _mm_min_ss(__m128 first, __m128 second) {
    SetSseLane(first, 0, SseLane(first, 0) < SseLane(second, 0) ? SseLane(first, 0) : SseLane(second, 0));
    return first;
}

inline __m128 _mm_max_ss(__m128 first, __m128 second) {
    SetSseLane(first, 0, SseLane(first, 0) > SseLane(second, 0) ? SseLane(first, 0) : SseLane(second, 0));
    return first;
}

inline __m128d _mm_min_sd(__m128d first, __m128d second) {
    SetSseLane(first, 0, SseLane(first, 0) < SseLane(second, 0) ? SseLane(first, 0) : SseLane(second, 0));
    return first;
}

inline __m128d _mm_max_sd(__m128d first, __m128d second) {
    SetSseLane(first, 0, SseLane(first, 0) > SseLane(second, 0) ? SseLane(first, 0) : SseLane(second, 0));
    return first;
}

inline __m128 _mm_shuffle_ps(__m128 first, __m128 second, int order) {
    __m128 result;
    SetSseBits<std::uint32_t>(result, 0, SseBits<std::uint32_t>(first, order & 3));
    SetSseBits<std::uint32_t>(result, 1, SseBits<std::uint32_t>(first, (order >> 2) & 3));
    SetSseBits<std::uint32_t>(result, 2, SseBits<std::uint32_t>(second, (order >> 4) & 3));
    SetSseBits<std::uint32_t>(result, 3, SseBits<std::uint32_t>(second, (order >> 6) & 3));
    return result;
}

inline __m128d _mm_shuffle_pd(__m128d first, __m128d second, int order) {
    __m128d result;
    SetSseBits<std::uint64_t>(result, 0, SseBits<std::uint64_t>(first, order & 1));
    SetSseBits<std::uint64_t>(result, 1, SseBits<std::uint64_t>(second, (order >> 1) & 1));
    return result;
}

inline __m128d _mm_unpackhi_pd(__m128d first, __m128d second) {
    return _mm_shuffle_pd(first, second, 3);
}

inline __m128 _mm_cmplt_ps(__m128 first, __m128 second) {
    __m128 result;
    for (int index = 0; index < 4; ++index) SetSseBits<std::uint32_t>(result, index, SseLane(first, index) < SseLane(second, index) ? ~0u : 0u);
    return result;
}

inline __m128d _mm_cmplt_pd(__m128d first, __m128d second) {
    __m128d result;
    for (int index = 0; index < 2; ++index) SetSseBits<std::uint64_t>(result, index, SseLane(first, index) < SseLane(second, index) ? ~0ull : 0ull);
    return result;
}

inline __m128 _mm_cmpeq_ps(__m128 first, __m128 second) {
    __m128 result;
    for (int index = 0; index < 4; ++index) SetSseBits<std::uint32_t>(result, index, SseLane(first, index) == SseLane(second, index) ? ~0u : 0u);
    return result;
}

inline __m128d _mm_cmpeq_pd(__m128d first, __m128d second) {
    __m128d result;
    for (int index = 0; index < 2; ++index) SetSseBits<std::uint64_t>(result, index, SseLane(first, index) == SseLane(second, index) ? ~0ull : 0ull);
    return result;
}

inline __m128 _mm_cmpnle_ss(__m128 first, __m128 second) {
    SetSseBits<std::uint32_t>(first, 0, !(SseLane(first, 0) <= SseLane(second, 0)) ? ~0u : 0u);
    return first;
}

inline __m128d _mm_cmpnle_sd(__m128d first, __m128d second) {
    SetSseBits<std::uint64_t>(first, 0, !(SseLane(first, 0) <= SseLane(second, 0)) ? ~0ull : 0ull);
    return first;
}

inline int _mm_movemask_ps(__m128 value) {
    int mask = 0;
    for (int index = 0; index < 4; ++index) mask |= static_cast<int>(SseBits<std::uint32_t>(value, index) >> 31) << index;
    return mask;
}

inline int _mm_movemask_pd(__m128d value) {
    return static_cast<int>(SseBits<std::uint64_t>(value, 0) >> 63) | (static_cast<int>(SseBits<std::uint64_t>(value, 1) >> 63) << 1);
}

inline __m128 _mm_and_ps(__m128 first, __m128 second) {
    for (int index = 0; index < 4; ++index) SetSseBits<std::uint32_t>(first, index, SseBits<std::uint32_t>(first, index) & SseBits<std::uint32_t>(second, index));
    return first;
}

inline __m128 _mm_or_ps(__m128 first, __m128 second) {
    for (int index = 0; index < 4; ++index) SetSseBits<std::uint32_t>(first, index, SseBits<std::uint32_t>(first, index) | SseBits<std::uint32_t>(second, index));
    return first;
}

inline __m128 _mm_andnot_ps(__m128 first, __m128 second) {
    for (int index = 0; index < 4; ++index) SetSseBits<std::uint32_t>(first, index, ~SseBits<std::uint32_t>(first, index) & SseBits<std::uint32_t>(second, index));
    return first;
}

inline __m128d _mm_and_pd(__m128d first, __m128d second) {
    for (int index = 0; index < 2; ++index) SetSseBits<std::uint64_t>(first, index, SseBits<std::uint64_t>(first, index) & SseBits<std::uint64_t>(second, index));
    return first;
}

inline __m128d _mm_or_pd(__m128d first, __m128d second) {
    for (int index = 0; index < 2; ++index) SetSseBits<std::uint64_t>(first, index, SseBits<std::uint64_t>(first, index) | SseBits<std::uint64_t>(second, index));
    return first;
}

inline __m128d _mm_andnot_pd(__m128d first, __m128d second) {
    for (int index = 0; index < 2; ++index) SetSseBits<std::uint64_t>(first, index, ~SseBits<std::uint64_t>(first, index) & SseBits<std::uint64_t>(second, index));
    return first;
}

inline int _mm_ucomigt_ss(__m128 first, __m128 second) { return SseLane(first, 0) > SseLane(second, 0) ? 1 : 0; }
inline int _mm_ucomige_ss(__m128 first, __m128 second) { return SseLane(first, 0) >= SseLane(second, 0) ? 1 : 0; }
inline int _mm_ucomigt_sd(__m128d first, __m128d second) { return SseLane(first, 0) > SseLane(second, 0) ? 1 : 0; }
inline int _mm_ucomige_sd(__m128d first, __m128d second) { return SseLane(first, 0) >= SseLane(second, 0) ? 1 : 0; }

#if defined(APS5_PORTABLE_SSE_TEST)
}
#endif

#endif

#endif
