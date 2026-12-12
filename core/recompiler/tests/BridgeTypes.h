#ifndef CORE_RECOMPILER_TESTS_BRIDGETYPES_H
#define CORE_RECOMPILER_TESTS_BRIDGETYPES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Pair {
    int64_t a;
    int64_t b;
};

struct Vec2 {
    float x;
    float y;
};

struct Mixed {
    double d;
    int64_t i;
};

struct Big {
    int64_t v[5];
};

typedef int (*Compare)(const void*, const void*);
typedef float (*FloatCallback)(float, double);
typedef uint64_t (*Unary)(uint64_t);
typedef uint64_t (*Binary)(uint64_t, uint64_t);
typedef uint64_t (*Wide)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double);
typedef struct Big (*BigCallback)(struct Pair, struct Vec2);

uint64_t host_add_many(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h);
double host_mix(int a, double b, float c, int64_t d, double e, unsigned char f, float g, double h, double i, double j, double k, double l, double m);
float host_scale(float x, float y);
struct Pair host_pair_make(int64_t a, int64_t b);
int64_t host_pair_sum(struct Pair pair, int64_t extra);
float host_vec_dot(struct Vec2 left, struct Vec2 right);
struct Vec2 host_vec_make(float x, float y);
struct Mixed host_mixed(struct Mixed value, int64_t scale);
int64_t host_big_sum(int64_t first, struct Big big, int64_t last);
struct Big host_big_make(int64_t seed);
void host_sort(int64_t* values, size_t count, Compare compare);
float host_apply_float(FloatCallback callback, float x, double y);
uint64_t host_twice(Unary callback, uint64_t value);
uint64_t host_wide(Wide callback, uint64_t seed);
int64_t host_big_callback(BigCallback callback, int64_t seed);
uint64_t host_add2(uint64_t a, uint64_t b);
Binary host_get_adder(void);
uint64_t host_call_binary(Binary callback, uint64_t a, uint64_t b);
double host_format_sum(const char* types, ...);
int64_t host_join_ints(int count, ...);
double host_weighted(int64_t bias, const char* types, ...);

#ifdef __cplusplus
}
#endif

#endif
