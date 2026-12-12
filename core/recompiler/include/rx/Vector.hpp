#ifndef CORE_RECOMPILER_INCLUDE_RX_VECTOR_HPP
#define CORE_RECOMPILER_INCLUDE_RX_VECTOR_HPP

#include "rx/Arithmetic.hpp"
#include "rx/Atomic.hpp"
#include "rx/Cpu.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

namespace rx {

template <typename T>
inline constexpr int LaneCount = static_cast<int>(16 / sizeof(T));

template <typename T>
[[gnu::always_inline]] inline T Lane(V128 vector, int index) {
    T value;
    std::memcpy(&value, reinterpret_cast<const unsigned char*>(&vector) + index * sizeof(T), sizeof(T));
    return value;
}

template <typename T>
[[gnu::always_inline]] inline void SetLane(V128& vector, int index, T value) {
    std::memcpy(reinterpret_cast<unsigned char*>(&vector) + index * sizeof(T), &value, sizeof(T));
}

template <typename T>
[[gnu::always_inline]] inline V128 Low(T value) {
    V128 vector{0, 0};
    SetLane<T>(vector, 0, value);
    return vector;
}

template <typename T, typename Operation>
[[gnu::always_inline]] inline V128 Map(V128 left, V128 right, Operation operation) {
    V128 result;
    for (int index = 0; index < LaneCount<T>; ++index) SetLane<T>(result, index, static_cast<T>(operation(Lane<T>(left, index), Lane<T>(right, index))));
    return result;
}

template <typename T, typename Operation>
[[gnu::always_inline]] inline V128 MapUnary(V128 source, Operation operation) {
    V128 result;
    for (int index = 0; index < LaneCount<T>; ++index) SetLane<T>(result, index, static_cast<T>(operation(Lane<T>(source, index))));
    return result;
}

template <typename T, typename Operation>
[[gnu::always_inline]] inline V128 MapLow(V128 destination, V128 source, Operation operation) {
    SetLane<T>(destination, 0, static_cast<T>(operation(Lane<T>(destination, 0), Lane<T>(source, 0))));
    return destination;
}

template <typename T>
[[gnu::always_inline]] inline T MinX86(T left, T right) {
    return left < right ? left : right;
}

template <typename T>
[[gnu::always_inline]] inline T MaxX86(T left, T right) {
    return left > right ? left : right;
}

template <typename T>
using SameSizeUnsigned = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;

template <typename T>
[[gnu::always_inline]] inline T AllOnes(bool condition) {
    return std::bit_cast<T>(condition ? ~SameSizeUnsigned<T>{0} : SameSizeUnsigned<T>{0});
}

template <typename T>
[[gnu::always_inline]] inline T CompareMask(T left, T right, unsigned predicate) {
    const bool unordered = std::isnan(left) || std::isnan(right);
    switch (predicate & 7) {
    case 0: return AllOnes<T>(!unordered && left == right);
    case 1: return AllOnes<T>(!unordered && left < right);
    case 2: return AllOnes<T>(!unordered && left <= right);
    case 3: return AllOnes<T>(unordered);
    case 4: return AllOnes<T>(unordered || left != right);
    case 5: return AllOnes<T>(unordered || !(left < right));
    case 6: return AllOnes<T>(unordered || !(left <= right));
    default: return AllOnes<T>(!unordered);
    }
}

template <typename T>
[[gnu::always_inline]] inline void CompareFlags(Flags& flags, T left, T right) {
    flags.of = flags.sf = flags.af = false;
    if (std::isnan(left) || std::isnan(right)) {
        flags.zf = flags.pf = flags.cf = true;
    } else {
        flags.pf = false;
        flags.zf = left == right;
        flags.cf = left < right;
    }
}

template <typename Integer, typename Float>
[[gnu::always_inline]] inline Integer InRangeOrIndefinite(Float value) {
    constexpr Float limit = static_cast<Float>(std::uint64_t{1} << (sizeof(Integer) * 8 - 1));
    if (std::isnan(value) || value >= limit || value < -limit) return std::numeric_limits<Integer>::min();
    return static_cast<Integer>(value);
}

template <typename Integer, typename Float>
[[gnu::always_inline]] inline Integer ConvertTruncate(Float value) {
    return InRangeOrIndefinite<Integer>(std::trunc(value));
}

template <typename Integer, typename Float>
[[gnu::always_inline]] inline Integer ConvertRound(Float value) {
    return InRangeOrIndefinite<Integer>(std::nearbyint(value));
}

template <typename T>
[[gnu::always_inline]] inline T RoundMode(T value, unsigned mode) {
    if ((mode & 4) != 0) return std::nearbyint(value);
    switch (mode & 3) {
    case 0: return std::nearbyint(value);
    case 1: return std::floor(value);
    case 2: return std::ceil(value);
    default: return std::trunc(value);
    }
}

template <typename T>
[[gnu::always_inline]] inline V128 ShiftLeft(V128 source, std::uint64_t count) {
    if (count >= sizeof(T) * 8) return V128{0, 0};
    return MapUnary<T>(source, [count](T value) { return static_cast<T>(value << count); });
}

template <typename T>
[[gnu::always_inline]] inline V128 ShiftRight(V128 source, std::uint64_t count) {
    if (count >= sizeof(T) * 8) return V128{0, 0};
    return MapUnary<T>(source, [count](T value) { return static_cast<T>(value >> count); });
}

template <typename T>
[[gnu::always_inline]] inline V128 ShiftRightArithmetic(V128 source, std::uint64_t count) {
    using Signed = std::make_signed_t<T>;
    const unsigned effective = count >= sizeof(T) * 8 ? sizeof(T) * 8 - 1 : static_cast<unsigned>(count);
    return MapUnary<T>(source, [effective](T value) { return static_cast<T>(static_cast<Signed>(value) >> effective); });
}

[[gnu::always_inline]] inline V128 ByteShiftLeft(V128 source, unsigned count) {
    V128 result{0, 0};
    if (count >= 16) return result;
    for (int index = 15; index >= static_cast<int>(count); --index) SetLane<std::uint8_t>(result, index, Lane<std::uint8_t>(source, index - count));
    return result;
}

[[gnu::always_inline]] inline V128 ByteShiftRight(V128 source, unsigned count) {
    V128 result{0, 0};
    if (count >= 16) return result;
    for (int index = 0; index + static_cast<int>(count) < 16; ++index) SetLane<std::uint8_t>(result, index, Lane<std::uint8_t>(source, index + count));
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 UnpackLow(V128 left, V128 right) {
    V128 result;
    for (int index = 0; index < LaneCount<T> / 2; ++index) {
        SetLane<T>(result, 2 * index, Lane<T>(left, index));
        SetLane<T>(result, 2 * index + 1, Lane<T>(right, index));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 UnpackHigh(V128 left, V128 right) {
    V128 result;
    constexpr int half = LaneCount<T> / 2;
    for (int index = 0; index < half; ++index) {
        SetLane<T>(result, 2 * index, Lane<T>(left, half + index));
        SetLane<T>(result, 2 * index + 1, Lane<T>(right, half + index));
    }
    return result;
}

template <typename Wide, typename Narrow>
[[gnu::always_inline]] inline Narrow Saturate(Wide value) {
    if (value > static_cast<Wide>(std::numeric_limits<Narrow>::max())) return std::numeric_limits<Narrow>::max();
    if (value < static_cast<Wide>(std::numeric_limits<Narrow>::min())) return std::numeric_limits<Narrow>::min();
    return static_cast<Narrow>(value);
}

template <typename Wide, typename Narrow>
[[gnu::always_inline]] inline V128 Pack(V128 left, V128 right) {
    V128 result;
    constexpr int count = LaneCount<Wide>;
    for (int index = 0; index < count; ++index) {
        SetLane<Narrow>(result, index, Saturate<Wide, Narrow>(Lane<Wide>(left, index)));
        SetLane<Narrow>(result, count + index, Saturate<Wide, Narrow>(Lane<Wide>(right, index)));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline std::uint32_t MoveMask(V128 source) {
    std::uint32_t mask = 0;
    for (int index = 0; index < LaneCount<T>; ++index) {
        const auto bits = Lane<SameSizeUnsigned<T>>(source, index);
        mask |= static_cast<std::uint32_t>(bits >> (sizeof(T) * 8 - 1)) << index;
    }
    return mask;
}

[[gnu::always_inline]] inline std::uint32_t ByteMoveMask(V128 source) {
    std::uint32_t mask = 0;
    for (int index = 0; index < 16; ++index) mask |= static_cast<std::uint32_t>(Lane<std::uint8_t>(source, index) >> 7) << index;
    return mask;
}

[[gnu::always_inline]] inline V128 Shuffle32(V128 source, unsigned order) {
    V128 result;
    for (int index = 0; index < 4; ++index) SetLane<std::uint32_t>(result, index, Lane<std::uint32_t>(source, (order >> (2 * index)) & 3));
    return result;
}

[[gnu::always_inline]] inline V128 ShuffleFloat(V128 destination, V128 source, unsigned order) {
    V128 result;
    SetLane<std::uint32_t>(result, 0, Lane<std::uint32_t>(destination, order & 3));
    SetLane<std::uint32_t>(result, 1, Lane<std::uint32_t>(destination, (order >> 2) & 3));
    SetLane<std::uint32_t>(result, 2, Lane<std::uint32_t>(source, (order >> 4) & 3));
    SetLane<std::uint32_t>(result, 3, Lane<std::uint32_t>(source, (order >> 6) & 3));
    return result;
}

[[gnu::always_inline]] inline V128 ShuffleDouble(V128 destination, V128 source, unsigned order) {
    return V128{(order & 1) ? destination.hi : destination.lo, (order & 2) ? source.hi : source.lo};
}

[[gnu::always_inline]] inline V128 ShuffleLowWords(V128 source, unsigned order) {
    V128 result = source;
    for (int index = 0; index < 4; ++index) SetLane<std::uint16_t>(result, index, Lane<std::uint16_t>(source, (order >> (2 * index)) & 3));
    return result;
}

[[gnu::always_inline]] inline V128 ShuffleHighWords(V128 source, unsigned order) {
    V128 result = source;
    for (int index = 0; index < 4; ++index) SetLane<std::uint16_t>(result, 4 + index, Lane<std::uint16_t>(source, 4 + ((order >> (2 * index)) & 3)));
    return result;
}

[[gnu::always_inline]] inline V128 ShuffleBytes(V128 destination, V128 control) {
    V128 result;
    for (int index = 0; index < 16; ++index) {
        const std::uint8_t selector = Lane<std::uint8_t>(control, index);
        SetLane<std::uint8_t>(result, index, (selector & 0x80) ? 0 : Lane<std::uint8_t>(destination, selector & 0xF));
    }
    return result;
}

[[gnu::always_inline]] inline V128 AlignRight(V128 destination, V128 source, unsigned count) {
    unsigned char bytes[32];
    std::memcpy(bytes, &source, 16);
    std::memcpy(bytes + 16, &destination, 16);
    V128 result{0, 0};
    for (int index = 0; index < 16; ++index) {
        const unsigned position = count + index;
        SetLane<std::uint8_t>(result, index, position < 32 ? bytes[position] : 0);
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 Blend(V128 destination, V128 source, unsigned mask) {
    V128 result = destination;
    for (int index = 0; index < LaneCount<T>; ++index) {
        if ((mask >> index) & 1) SetLane<T>(result, index, Lane<T>(source, index));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 BlendVariable(V128 destination, V128 source, V128 mask) {
    V128 result = destination;
    for (int index = 0; index < LaneCount<T>; ++index) {
        if (Lane<SameSizeUnsigned<T>>(mask, index) >> (sizeof(T) * 8 - 1)) SetLane<T>(result, index, Lane<T>(source, index));
    }
    return result;
}

[[gnu::always_inline]] inline V128 BlendBytes(V128 destination, V128 source, V128 mask) {
    V128 result = destination;
    for (int index = 0; index < 16; ++index) {
        if (Lane<std::uint8_t>(mask, index) & 0x80) SetLane<std::uint8_t>(result, index, Lane<std::uint8_t>(source, index));
    }
    return result;
}

template <typename Narrow, typename Wide>
[[gnu::always_inline]] inline V128 Extend(V128 source) {
    V128 result;
    for (int index = 0; index < LaneCount<Wide>; ++index) SetLane<Wide>(result, index, static_cast<Wide>(Lane<Narrow>(source, index)));
    return result;
}

[[gnu::always_inline]] inline V128 MultiplyUnsignedEven(V128 left, V128 right) {
    return V128{static_cast<std::uint64_t>(static_cast<std::uint32_t>(left.lo)) * static_cast<std::uint32_t>(right.lo),
        static_cast<std::uint64_t>(static_cast<std::uint32_t>(left.hi)) * static_cast<std::uint32_t>(right.hi)};
}

[[gnu::always_inline]] inline V128 MultiplyAddWords(V128 left, V128 right) {
    V128 result;
    for (int index = 0; index < 4; ++index) {
        const std::int32_t low = static_cast<std::int32_t>(Lane<std::int16_t>(left, 2 * index)) * Lane<std::int16_t>(right, 2 * index);
        const std::int32_t high = static_cast<std::int32_t>(Lane<std::int16_t>(left, 2 * index + 1)) * Lane<std::int16_t>(right, 2 * index + 1);
        SetLane<std::uint32_t>(result, index, static_cast<std::uint32_t>(low) + static_cast<std::uint32_t>(high));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 SumAbsoluteDifferences(V128 left, V128 right) {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    for (int index = 0; index < 8; ++index) {
        const int a = Lane<std::uint8_t>(left, index);
        const int b = Lane<std::uint8_t>(right, index);
        low += static_cast<std::uint64_t>(a > b ? a - b : b - a);
        const int c = Lane<std::uint8_t>(left, 8 + index);
        const int d = Lane<std::uint8_t>(right, 8 + index);
        high += static_cast<std::uint64_t>(c > d ? c - d : d - c);
    }
    return V128{low, high};
}

template <typename T>
[[gnu::always_inline]] inline V128 HorizontalAdd(V128 left, V128 right) {
    V128 result;
    constexpr int half = LaneCount<T> / 2;
    for (int index = 0; index < half; ++index) {
        SetLane<T>(result, index, static_cast<T>(Lane<T>(left, 2 * index) + Lane<T>(left, 2 * index + 1)));
        SetLane<T>(result, half + index, static_cast<T>(Lane<T>(right, 2 * index) + Lane<T>(right, 2 * index + 1)));
    }
    return result;
}

template <typename From, typename To, int Count, typename Operation>
[[gnu::always_inline]] inline V128 ConvertLanes(V128 source, Operation operation) {
    V128 result{0, 0};
    for (int index = 0; index < Count; ++index) SetLane<To>(result, index, static_cast<To>(operation(Lane<From>(source, index))));
    return result;
}

[[gnu::always_inline]] inline V128 InsertFloat(V128 destination, V128 source, unsigned control, bool sourceIsMemory) {
    const std::uint32_t value = Lane<std::uint32_t>(source, sourceIsMemory ? 0 : static_cast<int>((control >> 6) & 3));
    SetLane<std::uint32_t>(destination, static_cast<int>((control >> 4) & 3), value);
    for (int index = 0; index < 4; ++index) {
        if ((control >> index) & 1) SetLane<std::uint32_t>(destination, index, 0);
    }
    return destination;
}

[[gnu::always_inline]] inline void TestFlags(Flags& flags, V128 left, V128 right) {
    flags = Flags{};
    flags.zf = ((left.lo & right.lo) | (left.hi & right.hi)) == 0;
    flags.cf = ((~left.lo & right.lo) | (~left.hi & right.hi)) == 0;
}

struct V256 {
    V128 low;
    V128 high;
};

template <typename T>
[[gnu::always_inline]] inline V128 WithLane(V128 vector, int index, T value) {
    SetLane<T>(vector, index, value);
    return vector;
}

template <typename T>
[[gnu::always_inline]] inline V128 Broadcast(T value) {
    V128 result;
    for (int index = 0; index < LaneCount<T>; ++index) SetLane<T>(result, index, value);
    return result;
}

[[gnu::always_inline]] inline V128 And(V128 left, V128 right) {
    return V128{left.lo & right.lo, left.hi & right.hi};
}

[[gnu::always_inline]] inline V128 Or(V128 left, V128 right) {
    return V128{left.lo | right.lo, left.hi | right.hi};
}

[[gnu::always_inline]] inline V128 Xor(V128 left, V128 right) {
    return V128{left.lo ^ right.lo, left.hi ^ right.hi};
}

[[gnu::always_inline]] inline V128 AndNot(V128 left, V128 right) {
    return V128{~left.lo & right.lo, ~left.hi & right.hi};
}

template <typename T, typename Operation>
[[gnu::always_inline]] inline V128 MapIndexed(V128 left, V128 right, Operation operation) {
    V128 result;
    for (int index = 0; index < LaneCount<T>; ++index) SetLane<T>(result, index, static_cast<T>(operation(Lane<T>(left, index), Lane<T>(right, index), index)));
    return result;
}

template <typename T, typename Operation>
[[gnu::always_inline]] inline V128 Map3(V128 first, V128 second, V128 third, Operation operation) {
    V128 result;
    for (int index = 0; index < LaneCount<T>; ++index) {
        SetLane<T>(result, index, static_cast<T>(operation(Lane<T>(first, index), Lane<T>(second, index), Lane<T>(third, index), index)));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 HorizontalSubtract(V128 left, V128 right) {
    V128 result;
    constexpr int half = LaneCount<T> / 2;
    for (int index = 0; index < half; ++index) {
        SetLane<T>(result, index, static_cast<T>(Lane<T>(left, 2 * index) - Lane<T>(left, 2 * index + 1)));
        SetLane<T>(result, half + index, static_cast<T>(Lane<T>(right, 2 * index) - Lane<T>(right, 2 * index + 1)));
    }
    return result;
}

template <bool Subtract>
[[gnu::always_inline]] inline V128 HorizontalSaturate(V128 left, V128 right) {
    const auto combine = [](V128 source, int index) {
        const int first = Lane<std::int16_t>(source, 2 * index);
        const int second = Lane<std::int16_t>(source, 2 * index + 1);
        return Saturate<int, std::int16_t>(Subtract ? first - second : first + second);
    };
    V128 result;
    for (int index = 0; index < 4; ++index) {
        SetLane<std::int16_t>(result, index, combine(left, index));
        SetLane<std::int16_t>(result, 4 + index, combine(right, index));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 AddSubtract(V128 left, V128 right) {
    return MapIndexed<T>(left, right, [](T a, T b, int index) { return (index & 1) != 0 ? a + b : a - b; });
}

template <typename T>
[[gnu::always_inline]] inline V128 Sign(V128 left, V128 right) {
    return Map<T>(left, right, [](T a, T b) {
        using U = std::make_unsigned_t<T>;
        if (b < 0) return static_cast<T>(U{0} - static_cast<U>(a));
        return b == 0 ? T{0} : a;
    });
}

[[gnu::always_inline]] inline V128 MultiplyHighRoundScale(V128 left, V128 right) {
    return Map<std::int16_t>(left, right, [](std::int16_t a, std::int16_t b) { return static_cast<std::int16_t>((((int{a} * b) >> 14) + 1) >> 1); });
}

[[gnu::always_inline]] inline V128 MultiplyAddBytes(V128 left, V128 right) {
    V128 result;
    for (int index = 0; index < 8; ++index) {
        const int sum = int{Lane<std::uint8_t>(left, 2 * index)} * Lane<std::int8_t>(right, 2 * index) +
            int{Lane<std::uint8_t>(left, 2 * index + 1)} * Lane<std::int8_t>(right, 2 * index + 1);
        SetLane<std::int16_t>(result, index, Saturate<int, std::int16_t>(sum));
    }
    return result;
}

[[gnu::always_inline]] inline V128 MultiplySignedEven(V128 left, V128 right) {
    return V128{static_cast<std::uint64_t>(std::int64_t{Lane<std::int32_t>(left, 0)} * Lane<std::int32_t>(right, 0)),
        static_cast<std::uint64_t>(std::int64_t{Lane<std::int32_t>(left, 2)} * Lane<std::int32_t>(right, 2))};
}

template <typename T>
[[gnu::always_inline]] inline V128 DotProduct(V128 left, V128 right, unsigned control) {
    T products[LaneCount<T>];
    for (int index = 0; index < LaneCount<T>; ++index) {
        products[index] = ((control >> (4 + index)) & 1) != 0 ? static_cast<T>(Lane<T>(left, index) * Lane<T>(right, index)) : T{0};
    }
    T sum;
    if constexpr (LaneCount<T> == 4) {
        const T low = products[0] + products[1];
        const T high = products[2] + products[3];
        sum = low + high;
    } else {
        sum = products[0] + products[1];
    }
    V128 result{0, 0};
    for (int index = 0; index < LaneCount<T>; ++index) {
        if ((control >> index) & 1) SetLane<T>(result, index, sum);
    }
    return result;
}

[[gnu::always_inline]] inline V128 PermuteVariable32(V128 source, V128 control) {
    V128 result;
    for (int index = 0; index < 4; ++index) SetLane<std::uint32_t>(result, index, Lane<std::uint32_t>(source, static_cast<int>(Lane<std::uint32_t>(control, index) & 3)));
    return result;
}

[[gnu::always_inline]] inline V128 PermuteVariable64(V128 source, V128 control) {
    V128 result;
    for (int index = 0; index < 2; ++index) SetLane<std::uint64_t>(result, index, Lane<std::uint64_t>(source, static_cast<int>((Lane<std::uint64_t>(control, index) >> 1) & 1)));
    return result;
}

[[gnu::always_inline]] inline V256 Permute2x128(V128 firstLow, V128 firstHigh, V128 secondLow, V128 secondHigh, unsigned control) {
    const V128 parts[4] = {firstLow, firstHigh, secondLow, secondHigh};
    const V128 low = (control & 0x08) != 0 ? V128{0, 0} : parts[control & 3];
    const V128 high = (control & 0x80) != 0 ? V128{0, 0} : parts[(control >> 4) & 3];
    return V256{low, high};
}

[[gnu::always_inline]] inline V256 Permute4x64(V128 low, V128 high, unsigned control) {
    const std::uint64_t parts[4] = {low.lo, low.hi, high.lo, high.hi};
    return V256{V128{parts[control & 3], parts[(control >> 2) & 3]}, V128{parts[(control >> 4) & 3], parts[(control >> 6) & 3]}};
}

[[gnu::always_inline]] inline V256 Permute8x32(V128 tableLow, V128 tableHigh, V128 indexLow, V128 indexHigh) {
    std::uint32_t table[8];
    std::memcpy(table, &tableLow, 16);
    std::memcpy(table + 4, &tableHigh, 16);
    V256 result;
    for (int index = 0; index < 4; ++index) {
        SetLane<std::uint32_t>(result.low, index, table[Lane<std::uint32_t>(indexLow, index) & 7]);
        SetLane<std::uint32_t>(result.high, index, table[Lane<std::uint32_t>(indexHigh, index) & 7]);
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline V128 MaskedLoad(std::uint64_t address, V128 mask) {
    V128 result{0, 0};
    for (int index = 0; index < LaneCount<T>; ++index) {
        if (Lane<std::make_signed_t<T>>(mask, index) < 0) SetLane<T>(result, index, Load<T>(address + index * sizeof(T)));
    }
    return result;
}

template <typename T>
[[gnu::always_inline]] inline void MaskedStore(std::uint64_t address, V128 mask, V128 value) {
    for (int index = 0; index < LaneCount<T>; ++index) {
        if (Lane<std::make_signed_t<T>>(mask, index) < 0) Store<T>(address + index * sizeof(T), Lane<T>(value, index));
    }
}

[[gnu::always_inline]] inline void TestFlags(Flags& flags, V128 left, V128 right, V128 leftHigh, V128 rightHigh) {
    flags = Flags{};
    flags.zf = ((left.lo & right.lo) | (left.hi & right.hi) | (leftHigh.lo & rightHigh.lo) | (leftHigh.hi & rightHigh.hi)) == 0;
    flags.cf = ((~left.lo & right.lo) | (~left.hi & right.hi) | (~leftHigh.lo & rightHigh.lo) | (~leftHigh.hi & rightHigh.hi)) == 0;
}

template <typename T>
[[gnu::always_inline]] inline V128 SignBits(V128 value) {
    constexpr std::uint64_t mask = sizeof(T) == 4 ? 0x8000000080000000ull : 0x8000000000000000ull;
    return V128{value.lo & mask, value.hi & mask};
}

[[gnu::always_inline]] inline float HalfToFloat(std::uint16_t half) {
    const std::uint32_t sign = static_cast<std::uint32_t>(half & 0x8000) << 16;
    const std::uint32_t exponent = (half >> 10) & 0x1F;
    std::uint32_t mantissa = half & 0x3FF;
    std::uint32_t bits;
    if (exponent == 0x1F) {
        bits = sign | 0x7F800000u | (mantissa << 13) | (mantissa != 0 ? 0x400000u : 0u);
    } else if (exponent != 0) {
        bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
    } else if (mantissa == 0) {
        bits = sign;
    } else {
        int shift = 0;
        while ((mantissa & 0x400) == 0) {
            mantissa <<= 1;
            ++shift;
        }
        bits = sign | (static_cast<std::uint32_t>(113 - shift) << 23) | ((mantissa & 0x3FF) << 13);
    }
    return std::bit_cast<float>(bits);
}

[[gnu::always_inline]] inline std::uint16_t FloatToHalf(float value, unsigned mode) {
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const std::uint16_t sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000);
    const std::uint32_t magnitude = bits & 0x7FFFFFFF;
    if (magnitude >= 0x7F800000) {
        if (magnitude == 0x7F800000) return static_cast<std::uint16_t>(sign | 0x7C00);
        return static_cast<std::uint16_t>(sign | 0x7E00 | ((magnitude >> 13) & 0x3FF));
    }
    const bool negative = sign != 0;
    const unsigned rounding = (mode & 4) != 0 ? 0 : (mode & 3);
    const auto rounds = [&](bool inexact, bool aboveHalf, bool exactHalf, bool odd) {
        switch (rounding) {
        case 0: return aboveHalf || (exactHalf && odd);
        case 1: return negative && inexact;
        case 2: return !negative && inexact;
        default: return false;
        }
    };
    int exponent = static_cast<int>(magnitude >> 23) - 127;
    std::uint32_t mantissa = magnitude & 0x7FFFFF;
    if (exponent == -127) exponent = -126;
    else mantissa |= 0x800000;
    if (exponent > 15) {
        const bool toInfinity = rounding == 0 || (rounding == 1 && negative) || (rounding == 2 && !negative);
        return static_cast<std::uint16_t>(sign | (toInfinity ? 0x7C00 : 0x7BFF));
    }
    const unsigned shift = exponent >= -14 ? 13u : 13u + static_cast<unsigned>(-14 - exponent);
    std::uint32_t kept;
    std::uint32_t remainder;
    std::uint32_t halfway;
    if (shift >= 32) {
        kept = 0;
        remainder = mantissa;
        halfway = 0xFFFFFFFFu;
    } else {
        kept = mantissa >> shift;
        remainder = mantissa & ((1u << shift) - 1);
        halfway = 1u << (shift - 1);
    }
    std::uint32_t result = exponent >= -14 ? (static_cast<std::uint32_t>(exponent + 15) << 10) | (kept & 0x3FF) : kept;
    if (rounds(remainder != 0, remainder > halfway, remainder == halfway, (kept & 1) != 0)) ++result;
    if (result >= 0x7C00) {
        const bool toInfinity = rounding == 0 || (rounding == 1 && negative) || (rounding == 2 && !negative);
        result = toInfinity ? 0x7C00 : 0x7BFF;
    }
    return static_cast<std::uint16_t>(sign | result);
}

[[gnu::always_inline]] inline V128 HalvesToFloats(V128 source, int first) {
    V128 result;
    for (int index = 0; index < 4; ++index) SetLane<float>(result, index, HalfToFloat(Lane<std::uint16_t>(source, first + index)));
    return result;
}

[[gnu::always_inline]] inline std::uint64_t FloatsToHalves(V128 source, unsigned mode) {
    std::uint64_t result = 0;
    for (int index = 0; index < 4; ++index) result |= static_cast<std::uint64_t>(FloatToHalf(Lane<float>(source, index), mode)) << (16 * index);
    return result;
}

}

#endif
