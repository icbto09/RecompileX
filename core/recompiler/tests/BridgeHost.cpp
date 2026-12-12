#include "BridgeTypes.h"

#include "rx/Bridge.hpp"

#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <typeinfo>

template <>
struct rx::GuestAggregate<Vec2> {
    static constexpr ArgumentClass parts[2] = {ArgumentClass::Sse, ArgumentClass::None};
};

template <>
struct rx::GuestAggregate<Mixed> {
    static constexpr ArgumentClass parts[2] = {ArgumentClass::Sse, ArgumentClass::Integer};
};

struct HostVaList {
    std::uint32_t gpOffset;
    std::uint32_t fpOffset;
    void* overflow;
    void* save;
};

extern "C" {

double host_vformat_sum(const char* types, rx::GuestVaList* list);
double host_vweighted(int64_t bias, const char* types, HostVaList* list);

uint64_t host_add_many(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    return a + b * 2 + c * 3 + d * 5 + e * 7 + f * 11 + g * 13 + h * 17;
}

double host_mix(int a, double b, float c, int64_t d, double e, unsigned char f, float g, double h, double i, double j, double k, double l, double m) {
    return a * 0.5 + b * 1.25 + c * 2.0 + static_cast<double>(d % 1000) + e * 3.0 + f + g * 4.0 + h * 5.0 + i * 6.0 + j * 7.0 + k * 8.0 + l * 9.0 + m * 10.0;
}

float host_scale(float x, float y) {
    return x * 1.5f - y * 0.75f;
}

Pair host_pair_make(int64_t a, int64_t b) {
    return Pair{a * 3 - b, b ^ a};
}

int64_t host_pair_sum(Pair pair, int64_t extra) {
    return pair.a * 7 + pair.b * 11 + extra;
}

float host_vec_dot(Vec2 left, Vec2 right) {
    return left.x * right.x + left.y * right.y;
}

Vec2 host_vec_make(float x, float y) {
    return Vec2{x * 2.0f, y - 1.0f};
}

Mixed host_mixed(Mixed value, int64_t scale) {
    return Mixed{value.d * static_cast<double>(scale) + 0.5, value.i * scale - 3};
}

int64_t host_big_sum(int64_t first, Big big, int64_t last) {
    int64_t sum = first * 13;
    for (int index = 0; index < 5; ++index) sum = sum * 3 + big.v[index];
    return sum ^ last;
}

Big host_big_make(int64_t seed) {
    Big big;
    for (int index = 0; index < 5; ++index) big.v[index] = seed * (index + 1) - index;
    return big;
}

void host_sort(int64_t* values, size_t count, Compare compare) {
    for (size_t index = 1; index < count; ++index) {
        const int64_t value = values[index];
        size_t position = index;
        while (position > 0 && compare(&values[position - 1], &value) > 0) {
            values[position] = values[position - 1];
            --position;
        }
        values[position] = value;
    }
}

float host_apply_float(FloatCallback callback, float x, double y) {
    return callback(x, y) * 2.0f + callback(y > 0 ? 1.0f : -1.0f, x);
}

uint64_t host_twice(Unary callback, uint64_t value) {
    return callback(callback(value) + 1);
}

uint64_t host_wide(Wide callback, uint64_t seed) {
    return callback(seed, seed + 1, seed * 2, seed ^ 0xFF, 5, 6, seed >> 1, 8, static_cast<double>(seed % 4096) / 3.0);
}

int64_t host_big_callback(BigCallback callback, int64_t seed) {
    const Big big = callback(Pair{seed, seed * 2}, Vec2{1.5f, static_cast<float>(seed % 100)});
    return big.v[0] ^ (big.v[1] << 1) ^ (big.v[2] << 2) ^ (big.v[3] << 3) ^ (big.v[4] << 4);
}

uint64_t host_add2(uint64_t a, uint64_t b) {
    return a * 5 + b;
}

Binary host_get_adder() {
    return &host_add2;
}

uint64_t host_call_binary(Binary callback, uint64_t a, uint64_t b) {
    return callback(a, b) + callback(b, a);
}

double host_vformat_sum(const char* types, rx::GuestVaList* list) {
    rx::GuestVaReader reader(list);
    double sum = 0;
    double weight = 1;
    for (const char* type = types; *type != 0; ++type) {
        if (*type == 'i') sum += weight * static_cast<double>(reader.Next<std::int64_t>() & 0xFFFFFFFF);
        else sum += weight * reader.Next<double>();
        weight += 0.5;
    }
    return sum;
}

double host_format_sum(const char* types, ...) {
#if defined(__x86_64__)
    va_list arguments;
    va_start(arguments, types);
    const double result = host_vformat_sum(types, reinterpret_cast<rx::GuestVaList*>(arguments));
    va_end(arguments);
    return result;
#else
    static_cast<void>(types);
    std::abort();
#endif
}

int64_t host_join_ints(int count, ...) {
    va_list arguments;
    va_start(arguments, count);
    int64_t result = 0;
    for (int index = 0; index < count; ++index) result = result * 7 + va_arg(arguments, int);
    va_end(arguments);
    return result;
}

double host_vweighted(int64_t bias, const char* types, HostVaList* list) {
    return host_vformat_sum(types, reinterpret_cast<rx::GuestVaList*>(list)) + static_cast<double>(bias % 1000);
}

double host_weighted(int64_t bias, const char* types, ...) {
#if defined(__x86_64__)
    va_list arguments;
    va_start(arguments, types);
    const double result = host_vweighted(bias, types, reinterpret_cast<HostVaList*>(arguments));
    va_end(arguments);
    return result;
#else
    static_cast<void>(bias);
    static_cast<void>(types);
    std::abort();
#endif
}

}

namespace {

[[maybe_unused]] const bool registered = [] {
    static const rx::AggregateClass classes[] = {{typeid(Pair).name(), rx::ArgumentClass::Integer, rx::ArgumentClass::Integer}};
    rx::RegisterAggregateClasses(classes, 1);
    rx::RegisterBridge<&host_add_many>();
    rx::RegisterBridge<&host_mix>();
    rx::RegisterBridge<&host_scale>();
    rx::RegisterBridge<&host_pair_make>();
    rx::RegisterBridge<&host_pair_sum>();
    rx::RegisterBridge<&host_vec_dot>();
    rx::RegisterBridge<&host_vec_make>();
    rx::RegisterBridge<&host_mixed>();
    rx::RegisterBridge<&host_big_sum>();
    rx::RegisterBridge<&host_big_make>();
    rx::RegisterBridge<&host_sort>();
    rx::RegisterBridge<&host_apply_float>();
    rx::RegisterBridge<&host_twice>();
    rx::RegisterBridge<&host_wide>();
    rx::RegisterBridge<&host_big_callback>();
    rx::RegisterBridge<&host_add2>();
    rx::RegisterBridge<&host_get_adder>();
    rx::RegisterBridge<&host_call_binary>();
    rx::RegisterBridge<&host_vformat_sum>();
    rx::RegisterVariadicBridge<&host_vformat_sum>(reinterpret_cast<std::uint64_t>(&host_format_sum));
    rx::RegisterVariadicForward<&host_join_ints>();
    rx::RegisterVariadicBridge<&host_vweighted>(reinterpret_cast<std::uint64_t>(&host_weighted));
    return true;
}();

}
