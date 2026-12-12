#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTLONGDOUBLE_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTLONGDOUBLE_HPP

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace LibcDetail {

inline constexpr std::size_t GuestLongDoubleBytes = 16;

static_assert(std::numeric_limits<long double>::digits == 64 || std::numeric_limits<long double>::digits == 113 ||
    (std::numeric_limits<long double>::digits == 53 && sizeof(long double) == sizeof(double)));

inline double GuestExtendedToDouble(const void* source) {
    std::uint64_t mantissa;
    std::uint16_t signExponent;
    std::memcpy(&mantissa, source, sizeof(mantissa));
    std::memcpy(&signExponent, static_cast<const unsigned char*>(source) + 8, sizeof(signExponent));
    const bool negative = (signExponent & 0x8000) != 0;
    const int exponent = signExponent & 0x7FFF;
    double magnitude;
    if (exponent == 0x7FFF) {
        if ((mantissa << 1) == 0) {
            magnitude = std::numeric_limits<double>::infinity();
        } else {
            magnitude = std::bit_cast<double>(0x7FF8'0000'0000'0000ull | ((mantissa >> 11) & 0x000F'FFFF'FFFF'FFFFull));
        }
    } else if (mantissa == 0) {
        magnitude = 0.0;
    } else {
        magnitude = std::ldexp(static_cast<double>(mantissa), (exponent == 0 ? 1 : exponent) - 16383 - 63);
    }
    return negative ? -magnitude : magnitude;
}

inline void GuestExtendedFromDouble(void* target, double value) {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    const auto sign = static_cast<std::uint16_t>((bits >> 48) & 0x8000);
    int exponent = static_cast<int>((bits >> 52) & 0x7FF);
    std::uint64_t fraction = bits & 0x000F'FFFF'FFFF'FFFFull;
    std::uint64_t mantissa = 0;
    std::uint16_t signExponent = sign;
    if (exponent == 0x7FF) {
        mantissa = 0x8000'0000'0000'0000ull | (fraction << 11);
        signExponent |= 0x7FFF;
    } else if (exponent != 0 || fraction != 0) {
        if (exponent == 0) {
            exponent = 1;
            while ((fraction & 0x0010'0000'0000'0000ull) == 0) {
                fraction <<= 1;
                --exponent;
            }
            fraction &= 0x000F'FFFF'FFFF'FFFFull;
        }
        mantissa = 0x8000'0000'0000'0000ull | (fraction << 11);
        signExponent |= static_cast<std::uint16_t>(exponent - 1023 + 16383);
    }
    unsigned char bytes[GuestLongDoubleBytes] = {};
    std::memcpy(bytes, &mantissa, sizeof(mantissa));
    std::memcpy(bytes + 8, &signExponent, sizeof(signExponent));
    std::memcpy(target, bytes, sizeof(bytes));
}

inline long double GuestLongDoubleLoad(const void* source) {
    long double value;
    if constexpr (std::numeric_limits<long double>::digits == 53) {
        value = GuestExtendedToDouble(source);
    } else if constexpr (std::numeric_limits<long double>::digits == 64) {
        static_assert(std::numeric_limits<long double>::digits == 53 || sizeof(value) == GuestLongDoubleBytes);
        std::memcpy(&value, source, sizeof(value));
    } else {
        static_assert(std::numeric_limits<long double>::digits == 53 || sizeof(value) == GuestLongDoubleBytes);
        std::uint64_t mantissa;
        std::uint16_t signExponent;
        std::memcpy(&mantissa, source, sizeof(mantissa));
        std::memcpy(&signExponent, static_cast<const unsigned char*>(source) + 8, sizeof(signExponent));
        const std::uint64_t fraction = mantissa & 0x7FFF'FFFF'FFFF'FFFFull;
        const std::uint64_t low = fraction << 49;
        const std::uint64_t high = (fraction >> 15) | (static_cast<std::uint64_t>(signExponent & 0x7FFF) << 48) | (static_cast<std::uint64_t>(signExponent >> 15) << 63);
        std::memcpy(&value, &low, sizeof(low));
        std::memcpy(reinterpret_cast<unsigned char*>(&value) + 8, &high, sizeof(high));
    }
    return value;
}

inline void GuestLongDoubleStore(void* target, long double value) {
    if constexpr (std::numeric_limits<long double>::digits == 53) {
        GuestExtendedFromDouble(target, static_cast<double>(value));
    } else if constexpr (std::numeric_limits<long double>::digits == 64) {
        unsigned char bytes[GuestLongDoubleBytes] = {};
        std::memcpy(bytes, &value, 10);
        std::memcpy(target, bytes, sizeof(bytes));
    } else {
        std::uint64_t low;
        std::uint64_t high;
        std::memcpy(&low, &value, sizeof(low));
        std::memcpy(&high, reinterpret_cast<const unsigned char*>(&value) + 8, sizeof(high));
        const auto exponent = static_cast<std::uint16_t>((high >> 48) & 0x7FFF);
        std::uint64_t fraction = ((high & 0xFFFF'FFFF'FFFFull) << 15) | (low >> 49);
        if (exponent == 0x7FFF && fraction == 0 && (low & 0x0001'FFFF'FFFF'FFFFull) != 0) {
            fraction = 0x4000'0000'0000'0000ull;
        }
        const std::uint64_t mantissa = fraction | (exponent != 0 ? 0x8000'0000'0000'0000ull : 0);
        const auto signExponent = static_cast<std::uint16_t>(exponent | ((high >> 63) << 15));
        unsigned char bytes[GuestLongDoubleBytes] = {};
        std::memcpy(bytes, &mantissa, sizeof(mantissa));
        std::memcpy(bytes + 8, &signExponent, sizeof(signExponent));
        std::memcpy(target, bytes, sizeof(bytes));
    }
}

}

#endif
