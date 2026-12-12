#include "BridgeTypes.h"

#include <stdarg.h>

double host_vformat_sum(const char* types, va_list arguments);

static int CompareDescending(const void* left, const void* right) {
    const int64_t a = *(const int64_t*)left;
    const int64_t b = *(const int64_t*)right;
    return a < b ? 1 : (a > b ? -1 : 0);
}

static float Blend(float x, double y) {
    return x * 0.5f + (float)(y * 0.25);
}

static uint64_t Step(uint64_t value) {
    return host_add_many(value, 1, 2, 3, 4, 5, 6, 7) ^ (value >> 3);
}

static uint64_t WideCallback(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h, double scale) {
    return (a + b * 3 + c * 5 + d * 7 + e * 11 + f * 13 + g * 17 + h * 19) ^ (uint64_t)(int64_t)(scale * 1000.0);
}

static struct Big BigFrom(struct Pair pair, struct Vec2 vec) {
    struct Big big;
    for (int index = 0; index < 5; ++index) big.v[index] = pair.a * index + pair.b - (int64_t)(vec.x * (float)index) + (int64_t)vec.y;
    return big;
}

uint64_t rx_bridge_integers(uint64_t a, uint64_t b, uint64_t c) {
    return host_add_many(a, b, c, a ^ b, b ^ c, a + c, a * 3, c - b) ^ host_add2(a, c);
}

uint64_t rx_bridge_floats(uint64_t a, uint64_t b, uint64_t c) {
    const double x = (double)(int64_t)a / 1048576.0;
    const float y = (float)(int32_t)b / 64.0f;
    const double mixed = host_mix((int)c, x, y, (int64_t)b, x * 2.0, (unsigned char)a, y * 3.0f, 1.5, x - 1.0, 2.25, x * x, -3.5, (double)(c & 0xFFFF));
    const float scaled = host_scale(y, (float)x);
    uint64_t bits;
    __builtin_memcpy(&bits, &mixed, sizeof(bits));
    uint32_t floatBits;
    __builtin_memcpy(&floatBits, &scaled, sizeof(floatBits));
    return bits ^ ((uint64_t)floatBits << 3);
}

uint64_t rx_bridge_structs(uint64_t a, uint64_t b, uint64_t c) {
    const struct Pair pair = host_pair_make((int64_t)a, (int64_t)b);
    const int64_t pairSum = host_pair_sum(pair, (int64_t)c);
    const struct Vec2 left = host_vec_make((float)(int16_t)a, (float)(int16_t)b);
    const struct Vec2 right = {(float)(int8_t)c, 0.5f};
    const float dot = host_vec_dot(left, right);
    const struct Mixed mixed = host_mixed((struct Mixed){(double)(int32_t)a / 3.0, (int64_t)b}, (int64_t)(c & 0xFF));
    struct Big big = host_big_make((int64_t)c);
    big.v[2] ^= (int64_t)a;
    const int64_t bigSum = host_big_sum((int64_t)b, big, (int64_t)a);
    uint32_t dotBits;
    __builtin_memcpy(&dotBits, &dot, sizeof(dotBits));
    uint64_t mixedBits;
    __builtin_memcpy(&mixedBits, &mixed.d, sizeof(mixedBits));
    return (uint64_t)pairSum ^ ((uint64_t)dotBits << 5) ^ mixedBits ^ (uint64_t)mixed.i ^ (uint64_t)bigSum ^ (uint64_t)pair.b;
}

uint64_t rx_bridge_sort(uint64_t a, uint64_t b, uint64_t c) {
    int64_t* values = (int64_t*)a;
    const size_t count = 8 + (size_t)(b % 24);
    host_sort(values, count, CompareDescending);
    uint64_t result = c;
    for (size_t index = 0; index < count; ++index) result = result * 31 + (uint64_t)values[index];
    return result;
}

uint64_t rx_bridge_callbacks(uint64_t a, uint64_t b, uint64_t c) {
    const float applied = host_apply_float(Blend, (float)(int16_t)a, (double)(int32_t)b / 7.0);
    uint32_t appliedBits;
    __builtin_memcpy(&appliedBits, &applied, sizeof(appliedBits));
    const uint64_t twice = host_twice(Step, c);
    const uint64_t wide = host_wide(WideCallback, a ^ b);
    const int64_t big = host_big_callback(BigFrom, (int64_t)c);
    return appliedBits ^ twice ^ (wide << 1) ^ (uint64_t)big;
}

uint64_t rx_bridge_pointers(uint64_t a, uint64_t b, uint64_t c) {
    const Binary adder = host_get_adder();
    const uint64_t direct = adder(a, b);
    const uint64_t passed = host_call_binary(host_add2, b, c);
    const uint64_t viaHost = host_call_binary(adder, a, c);
    return direct ^ (passed << 2) ^ (viaHost << 4);
}

static double FormatSum(const char* types, ...) {
    va_list arguments;
    va_start(arguments, types);
    const double result = host_vformat_sum(types, arguments);
    va_end(arguments);
    return result;
}

uint64_t rx_bridge_variadic(uint64_t a, uint64_t b, uint64_t c) {
    const double x = (double)(int32_t)a / 16.0;
    const double first = host_format_sum("idid", (int)b, x, (int64_t)c, x * 2.0);
    const double second = host_format_sum("iiiiiiiidddddddddd", 1, 2, 3, (int)a, 5, 6, (int)b, 8, 0.5, 1.5, x, 3.5, 4.5, 5.5, 6.5, x * 3.0, 8.5, 9.5);
    const double third = FormatSum("didi", x, (int)c, 2.0, (int)a);
    const double fourth = FormatSum("iiiiiiidi", 1, (int)a, 3, 4, 5, 6, 7, x, (int)b);
    uint64_t bits[4];
    __builtin_memcpy(&bits[0], &first, 8);
    __builtin_memcpy(&bits[1], &second, 8);
    __builtin_memcpy(&bits[2], &third, 8);
    __builtin_memcpy(&bits[3], &fourth, 8);
    return bits[0] ^ (bits[1] >> 1) ^ (bits[2] << 1) ^ (bits[3] >> 2);
}

uint64_t rx_bridge_forward(uint64_t a, uint64_t b, uint64_t c) {
    const int64_t three = host_join_ints(3, (int)a, (long)b, (short)c);
    const int64_t eight = host_join_ints(8, 1, (int)b, 3, 4, (int)c, 6, 7, (int)a);
    const double weighted = host_weighted((int64_t)c, "ddii", (double)(int16_t)a, 0.25, (int)b, 7);
    uint64_t bits;
    __builtin_memcpy(&bits, &weighted, sizeof(bits));
    return (uint64_t)three ^ ((uint64_t)eight << 1) ^ bits;
}
