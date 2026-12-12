#include <stdint.h>


static uint64_t DoubleBits(double value) {
    uint64_t bits;
    __builtin_memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static uint64_t FloatBits(float value) {
    uint32_t bits;
    __builtin_memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static double Scaled(uint64_t value, double scale) {
    return (double)(int64_t)value / scale;
}

uint64_t rx_f_arithmetic(uint64_t a, uint64_t b, uint64_t c) {
    const double x = Scaled(a, 1048576.0);
    const double y = Scaled(b, 4096.0) + 0.25;
    const float z = (float)(int32_t)c * 0.5f;
    const double result = (x * y - x / (y == 0.0 ? 1.0 : y)) + (double)z;
    const float single = z * 3.0f - (float)x / 7.0f + z / ((float)y + 1.5f);
    return DoubleBits(result) ^ (FloatBits(single) << 7);
}

uint64_t rx_f_compare(uint64_t a, uint64_t b, uint64_t c) {
    double x = Scaled(a, 65536.0);
    double y = Scaled(b, 65536.0);
    if ((c & 3) == 0) x = __builtin_nan("");
    if ((c & 12) == 4) y = x;
    uint64_t mask = 0;
    mask |= (uint64_t)(x < y) << 0;
    mask |= (uint64_t)(x <= y) << 1;
    mask |= (uint64_t)(x == y) << 2;
    mask |= (uint64_t)(x != y) << 3;
    mask |= (uint64_t)(x > y) << 4;
    mask |= (uint64_t)(x >= y) << 5;
    mask |= (uint64_t)__builtin_isunordered(x, y) << 6;
    const float f = (float)x;
    const float g = (float)y;
    mask |= (uint64_t)(f < g) << 7;
    mask |= (uint64_t)(f == g) << 8;
    if (x < y) mask += 1000;
    else if (x > y) mask += 2000;
    else if (x == y) mask += 3000;
    else mask += 4000;
    return mask;
}

uint64_t rx_f_convert(uint64_t a, uint64_t b, uint64_t c) {
    const double x = Scaled(a, 1099511627776.0);
    const float y = (float)Scaled(b, 1048576.0);
    const int32_t narrow = (int32_t)(x / 4.0);
    const int64_t wide = (int64_t)(y * 1000.0f);
    const float fromWide = (float)(int64_t)a;
    const double fromNarrow = (double)(int32_t)c;
    const double fromUnsigned = (double)(uint32_t)c;
    const double fromUnsigned64 = (double)a;
    const uint64_t toUnsigned = (uint64_t)(x < 0 ? -x : x);
    const float rounded = (float)x;
    const double widened = (double)y;
    return (uint64_t)narrow ^ (uint64_t)wide ^ FloatBits(fromWide) ^ DoubleBits(fromNarrow) ^ DoubleBits(fromUnsigned) ^ (DoubleBits(fromUnsigned64) >> 3) ^
        toUnsigned ^ (FloatBits(rounded) << 11) ^ (DoubleBits(widened) >> 5);
}

uint64_t rx_f_min_max(uint64_t a, uint64_t b, uint64_t c) {
    double x = Scaled(a, 1024.0);
    double y = Scaled(b, 1024.0);
    if ((c & 7) == 0) x = __builtin_nan("");
    if ((c & 7) == 1) y = 0.0;
    if ((c & 7) == 2) x = -0.0;
    const double smallest = x < y ? x : y;
    const double largest = x > y ? x : y;
    const float f = (float)x;
    const float g = (float)y;
    const float smallestFloat = f < g ? f : g;
    const float largestFloat = f > g ? f : g;
    return DoubleBits(smallest) ^ (DoubleBits(largest) >> 1) ^ (FloatBits(smallestFloat) << 3) ^ (FloatBits(largestFloat) << 17);
}

uint64_t rx_f_sqrt_abs(uint64_t a, uint64_t b, uint64_t c) {
    const double x = Scaled(a, 1048576.0);
    const float y = (float)Scaled(b, 1024.0);
    const double magnitude = __builtin_fabs(x);
    const double root = __builtin_sqrt(magnitude);
    const float rootFloat = __builtin_sqrtf(__builtin_fabsf(y));
    const double negated = -x;
    const float negatedFloat = -y;
    const double signedRoot = __builtin_copysign(root, (double)(int64_t)c);
    return DoubleBits(root) ^ (DoubleBits(negated) >> 2) ^ FloatBits(rootFloat) ^ (FloatBits(negatedFloat) << 13) ^ DoubleBits(signedRoot);
}

uint64_t rx_f_polynomial(uint64_t a, uint64_t b, uint64_t c) {
    const double x = Scaled(a, 1099511627776.0);
    double coefficients[6];
    for (int index = 0; index < 6; ++index) coefficients[index] = Scaled(b >> (index * 8), 256.0) + index;
    double result = 0;
    for (int index = 5; index >= 0; --index) result = result * x + coefficients[index];
    float single = 0;
    for (int index = 0; index < (int)(c % 32); ++index) single = single * 0.5f + (float)index;
    return DoubleBits(result) ^ FloatBits(single);
}

uint64_t rx_f_round(uint64_t a, uint64_t b, uint64_t c) {
    const double x = Scaled(a, 1048576.0);
    const float y = (float)Scaled(b, 4096.0);
    (void)c;
    return DoubleBits(__builtin_floor(x)) ^ (DoubleBits(__builtin_ceil(x)) >> 1) ^ (DoubleBits(__builtin_trunc(x)) >> 2) ^
        (DoubleBits(__builtin_nearbyint(x)) >> 3) ^ FloatBits(__builtin_floorf(y)) ^ (FloatBits(__builtin_ceilf(y)) << 9) ^
        (FloatBits(__builtin_truncf(y)) << 18);
}

uint64_t rx_f_mixed(uint64_t a, uint64_t b, uint64_t c) {
    float values[8];
    for (int index = 0; index < 8; ++index) values[index] = (float)(int16_t)(a >> (index * 8)) / 16.0f;
    double total = 0;
    float product = 1;
    for (int index = 0; index < 8; ++index) {
        total += values[index] * (double)(int8_t)(b >> index);
        if (values[index] != 0.0f) product *= values[index] > 0 ? 1.0625f : 0.9375f;
    }
    const int32_t truncated = (int32_t)(total / 3.0);
    return DoubleBits(total) ^ FloatBits(product) ^ (uint64_t)(int64_t)truncated ^ (c & 0xFF);
}
