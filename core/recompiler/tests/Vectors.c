#include <stddef.h>
#include <stdint.h>

uint64_t rx_v_saxpy(uint64_t a, uint64_t b, uint64_t c) {
    float* x = (float*)a;
    float* y = x + 1024;
    const float scale = (float)(int32_t)(b % 1000) / 8.0f;
    const size_t count = 256 + (size_t)(c % 64);
    for (size_t index = 0; index < count; ++index) y[index] = scale * x[index] + y[index];
    return count;
}

uint64_t rx_v_int32(uint64_t a, uint64_t b, uint64_t c) {
    int32_t* left = (int32_t*)a;
    int32_t* right = left + 2048;
    int32_t* out = right + 2048;
    const size_t count = 512 + (size_t)(b % 128);
    for (size_t index = 0; index < count; ++index) {
        const int32_t sum = left[index] + right[index];
        const int32_t product = left[index] * (int32_t)c;
        out[index] = (sum > product ? sum : product) - (right[index] >> 3) + (int32_t)((uint32_t)left[index] >> 5);
    }
    int64_t total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    return (uint64_t)total;
}

uint64_t rx_v_bytes(uint64_t a, uint64_t b, uint64_t c) {
    uint8_t* left = (uint8_t*)a;
    uint8_t* right = left + 8192;
    uint8_t* out = right + 8192;
    const uint8_t key = (uint8_t)c;
    const size_t count = 4096 + (size_t)(b % 512);
    size_t matches = 0;
    for (size_t index = 0; index < count; ++index) {
        const unsigned sum = (unsigned)left[index] + right[index];
        const uint8_t saturated = sum > 255 ? 255 : (uint8_t)sum;
        const uint8_t average = (uint8_t)((left[index] + right[index] + 1) >> 1);
        const uint8_t smallest = left[index] < right[index] ? left[index] : right[index];
        out[index] = (uint8_t)(saturated ^ average ^ smallest);
        matches += left[index] == key;
    }
    return matches;
}

uint64_t rx_v_int16(uint64_t a, uint64_t b, uint64_t c) {
    int16_t* left = (int16_t*)a;
    int16_t* right = left + 4096;
    int16_t* out = right + 4096;
    const size_t count = 1024 + (size_t)(b % 256);
    const int shift = (int)(c % 8);
    for (size_t index = 0; index < count; ++index) {
        out[index] = (int16_t)((left[index] * right[index]) + (left[index] >> shift) - (int16_t)((uint16_t)right[index] << 1));
    }
    int32_t total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    return (uint64_t)(int64_t)total;
}

uint64_t rx_v_float_math(uint64_t a, uint64_t b, uint64_t c) {
    float* values = (float*)a;
    float* out = values + 4096;
    const size_t count = 1024 + (size_t)(b % 64);
    const float bias = (float)(int32_t)(c % 100) * 0.25f;
    for (size_t index = 0; index < count; ++index) {
        const float value = values[index];
        const float clamped = value < -100.0f ? -100.0f : (value > 100.0f ? 100.0f : value);
        out[index] = __builtin_sqrtf(__builtin_fabsf(clamped)) + bias * clamped - clamped / 3.0f;
    }
    float total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    uint32_t bits;
    __builtin_memcpy(&bits, &total, sizeof(bits));
    return bits;
}

uint64_t rx_v_convert(uint64_t a, uint64_t b, uint64_t c) {
    int32_t* integers = (int32_t*)a;
    float* floats = (float*)(integers + 4096);
    int32_t* back = integers + 8192;
    const size_t count = 1024 + (size_t)(b % 64);
    const float scale = 1.0f + (float)(c % 16);
    for (size_t index = 0; index < count; ++index) floats[index] = (float)(integers[index] >> 8) * scale;
    for (size_t index = 0; index < count; ++index) back[index] = (int32_t)(floats[index] / (scale * 2.0f));
    int64_t total = 0;
    for (size_t index = 0; index < count; ++index) total += back[index];
    return (uint64_t)total;
}

uint64_t rx_v_widen(uint64_t a, uint64_t b, uint64_t c) {
    const uint8_t* bytes = (const uint8_t*)a;
    const int16_t* shorts = (const int16_t*)(bytes + 16384);
    const size_t count = 2048 + (size_t)(b % 256);
    uint32_t total = (uint32_t)c;
    int64_t signedTotal = 0;
    for (size_t index = 0; index < count; ++index) total += bytes[index];
    for (size_t index = 0; index < count; ++index) signedTotal += shorts[index];
    return ((uint64_t)total << 32) ^ (uint64_t)signedTotal;
}

uint64_t rx_v_reverse(uint64_t a, uint64_t b, uint64_t c) {
    uint32_t* values = (uint32_t*)a;
    uint32_t* out = values + 4096;
    const size_t count = 1024 + (size_t)(b % 16) * 4;
    for (size_t index = 0; index < count; ++index) out[index] = values[count - 1 - index] ^ (uint32_t)c;
    uint8_t* bytes = (uint8_t*)(values + 8192);
    for (size_t index = 0; index < 1024; ++index) bytes[1024 + index] = bytes[1023 - index];
    return out[0] + out[count - 1];
}

uint64_t rx_v_double(uint64_t a, uint64_t b, uint64_t c) {
    const float* values = (const float*)a;
    double* out = (double*)(values + 4096);
    const size_t count = 512 + (size_t)(b % 32);
    const double scale = (double)(c % 1000) / 128.0;
    for (size_t index = 0; index < count; ++index) out[index] = (double)values[index] * scale + (double)values[index + 1];
    double total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    uint64_t bits;
    __builtin_memcpy(&bits, &total, sizeof(bits));
    return bits;
}
