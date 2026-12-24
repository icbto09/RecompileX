#include <immintrin.h>
#include <stdint.h>

uint64_t rx_atomic_fetch(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t* quads = (uint64_t*)a;
    uint32_t* words = (uint32_t*)(a + 64);
    uint16_t* halves = (uint16_t*)(a + 128);
    uint8_t* bytes = (uint8_t*)(a + 192);
    uint64_t result = __atomic_fetch_add(&quads[0], b, __ATOMIC_SEQ_CST);
    result ^= __atomic_fetch_sub(&words[1], (uint32_t)c, __ATOMIC_SEQ_CST);
    result += __atomic_fetch_add(&halves[2], (uint16_t)b, __ATOMIC_SEQ_CST);
    result ^= __atomic_fetch_add(&bytes[3], (uint8_t)c, __ATOMIC_SEQ_CST);
    __atomic_fetch_add(&quads[1], c, __ATOMIC_SEQ_CST);
    __atomic_fetch_and(&quads[2], b, __ATOMIC_SEQ_CST);
    __atomic_fetch_or(&words[5], (uint32_t)c, __ATOMIC_SEQ_CST);
    __atomic_fetch_xor(&halves[6], (uint16_t)b, __ATOMIC_SEQ_CST);
    if (__atomic_sub_fetch(&quads[3], 1, __ATOMIC_SEQ_CST) == 0) result += 1;
    if (__atomic_add_fetch(&words[7], (uint32_t)b, __ATOMIC_SEQ_CST) == 0) result += 2;
    if ((int32_t)__atomic_and_fetch(&words[8], (uint32_t)c, __ATOMIC_SEQ_CST) < 0) result += 4;
    result += __atomic_fetch_or(&quads[4], c, __ATOMIC_SEQ_CST);
    result ^= __atomic_fetch_and(&words[10], (uint32_t)b, __ATOMIC_SEQ_CST);
    return result;
}

uint64_t rx_atomic_exchange(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t* quads = (uint64_t*)a;
    uint32_t* words = (uint32_t*)(a + 64);
    uint64_t result = __atomic_exchange_n(&quads[0], b, __ATOMIC_SEQ_CST);
    result ^= __atomic_exchange_n(&words[3], (uint32_t)c, __ATOMIC_SEQ_CST);
    uint64_t expected = (b & 1) ? quads[1] : c;
    if (__atomic_compare_exchange_n(&quads[1], &expected, b ^ c, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) result += 1;
    result ^= expected;
    uint32_t narrow = (c & 1) ? words[4] : (uint32_t)b;
    if (__atomic_compare_exchange_n(&words[4], &narrow, (uint32_t)c, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) result += 2;
    result ^= (uint64_t)narrow << 7;
    uint8_t small = (b & 2) ? *(uint8_t*)(a + 40) : (uint8_t)c;
    if (__atomic_compare_exchange_n((uint8_t*)(a + 40), &small, (uint8_t)b, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) result += 4;
    result ^= (uint64_t)small << 13;
    unsigned __int128* wide = (unsigned __int128*)(a + 128);
    const unsigned __int128 old = (b & 4) ? *wide : ((unsigned __int128)c << 64 | b);
    const unsigned __int128 desired = ((unsigned __int128)b << 64) | c;
    if (__sync_bool_compare_and_swap(wide, old, desired)) result += 8;
    result ^= (uint64_t)(*wide >> 32);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    _mm_lfence();
    _mm_sfence();
    _mm_mfence();
    return result;
}

uint64_t rx_atomic_bits(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t* quads = (uint64_t*)a;
    uint32_t* words = (uint32_t*)(a + 64);
    uint64_t result = 0;
    if (__atomic_fetch_or(&quads[0], 1ull << 37, __ATOMIC_SEQ_CST) & (1ull << 37)) result |= 1;
    if (__atomic_fetch_and(&quads[1], ~(1ull << 5), __ATOMIC_SEQ_CST) & (1ull << 5)) result |= 2;
    if (__atomic_fetch_xor(&words[2], 1u << 31, __ATOMIC_SEQ_CST) & (1u << 31)) result |= 4;
    if (__atomic_fetch_or(&words[3], 1u << 3, __ATOMIC_SEQ_CST) & (1u << 3)) result |= 8;
    return result ^ b ^ (c << 4);
}

uint64_t rx_atomic_asm(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t* quads = (uint64_t*)a;
    uint32_t* words = (uint32_t*)(a + 64);
    uint64_t result = 0;
    char zero;
    char carry;
    char sign;
    __asm__ volatile("lock incq %0" : "+m"(quads[0]), "=@ccz"(zero) : : "cc");
    result |= (uint64_t)zero;
    __asm__ volatile("lock decl %0" : "+m"(words[1]), "=@ccs"(sign) : : "cc");
    result |= (uint64_t)sign << 1;
    __asm__ volatile("lock negq %0" : "+m"(quads[2]), "=@ccc"(carry) : : "cc");
    result |= (uint64_t)carry << 2;
    __asm__ volatile("lock notl %0" : "+m"(words[6]) : : "cc");
    __asm__ volatile("stc\n\tlock adcq %2, %0" : "+m"(quads[4]), "=@ccc"(carry) : "r"(b) : "cc");
    result |= (uint64_t)carry << 3;
    __asm__ volatile("clc\n\tlock sbbl %2, %0" : "+m"(words[10]), "=@ccc"(carry) : "r"((uint32_t)c) : "cc");
    result |= (uint64_t)carry << 4;
    __asm__ volatile("bt $0, %2\n\tlock sbbq %3, %0" : "+m"(quads[6]), "=@ccc"(carry) : "r"(c), "r"(b) : "cc");
    result |= (uint64_t)carry << 5;
    uint64_t added = c;
    __asm__ volatile("lock xaddq %0, %1" : "+r"(added), "+m"(quads[7]), "=@cco"(carry) : : "cc");
    result ^= added;
    result |= (uint64_t)carry << 6;
    uint16_t small = (uint16_t)b;
    __asm__ volatile("lock xaddw %0, %1" : "+r"(small), "+m"(*(uint16_t*)(a + 100)) : : "cc");
    result ^= (uint64_t)small << 20;
    uint64_t left = b;
    uint64_t right = c;
    __asm__ volatile("xaddq %0, %1" : "+r"(left), "+r"(right) : : "cc");
    result ^= left + right * 3;
    uint32_t low = (uint32_t)((b & 8) ? words[30] : (uint32_t)c);
    uint32_t high = (uint32_t)((b & 8) ? words[31] : (uint32_t)(c >> 32));
    __asm__ volatile("lock cmpxchg8b %0" : "+m"(*(uint64_t*)(a + 120)), "+a"(low), "+d"(high), "=@ccz"(zero) : "b"((uint32_t)b), "c"((uint32_t)(b >> 32)) : "cc");
    result ^= ((uint64_t)high << 32 | low) ^ ((uint64_t)zero << 8);
    uint64_t accumulator = (c & 2) ? b : quads[16];
    uint64_t target = c;
    __asm__ volatile("cmpxchgq %3, %1" : "+a"(accumulator), "+r"(target), "=@ccz"(zero) : "r"(b ^ 5) : "cc");
    result ^= accumulator ^ (target << 1) ^ ((uint64_t)zero << 9);
    uint32_t narrowAccumulator = (uint32_t)((c & 4) ? quads[17] : b);
    __asm__ volatile("lock cmpxchgl %3, %1" : "+a"(narrowAccumulator), "+m"(*(uint32_t*)(a + 136)), "=@ccz"(zero) : "r"((uint32_t)c) : "cc");
    result ^= narrowAccumulator ^ ((uint64_t)zero << 10);
    uint8_t byteAccumulator = (uint8_t)((c & 8) ? *(uint8_t*)(a + 144) : b);
    __asm__ volatile("lock cmpxchgb %3, %1" : "+a"(byteAccumulator), "+m"(*(uint8_t*)(a + 144)), "=@ccb"(carry) : "q"((uint8_t)c) : "cc");
    result ^= (uint64_t)byteAccumulator << 24 ^ ((uint64_t)carry << 11);
    uint64_t swapped = c;
    __asm__ volatile("xchgq %0, %1" : "+r"(swapped), "+m"(quads[19]));
    result ^= swapped;
    __asm__ volatile("lock btsq $45, %0" : "+m"(quads[20]), "=@ccc"(carry) : : "cc");
    result |= (uint64_t)carry << 12;
    __asm__ volatile("lock btrl $7, %0" : "+m"(words[42]), "=@ccc"(carry) : : "cc");
    result |= (uint64_t)carry << 13;
    __asm__ volatile("lock btcw $9, %0" : "+m"(*(uint16_t*)(a + 172)), "=@ccc"(carry) : : "cc");
    result |= (uint64_t)carry << 14;
    __asm__ volatile("lock orq %2, %0" : "+m"(*(uint64_t*)(a + 181)), "=@ccs"(sign) : "r"(c) : "cc");
    result |= (uint64_t)sign << 15;
    return result;
}

#define BIT_STRING(instruction, type, index) \
    __asm__ volatile(instruction " %2, %0" : "+m"(*(type*)middle), "=@ccc"(carry) : "r"((type)(index)) : "cc", "memory"); \
    result = (result << 1 | (uint64_t)carry) ^ result >> 63

#define BIT_STRINGS(prefix, suffix, type, bits) \
    BIT_STRING("bt" suffix, type, ((int64_t)(b << (64 - bits))) >> (64 - bits)); \
    BIT_STRING(prefix "bts" suffix, type, ((int64_t)((b >> 7) << (64 - bits))) >> (64 - bits)); \
    BIT_STRING(prefix "btr" suffix, type, ((int64_t)((c >> 3) << (64 - bits))) >> (64 - bits)); \
    BIT_STRING(prefix "btc" suffix, type, ((int64_t)((c >> 11) << (64 - bits))) >> (64 - bits)); \
    BIT_STRING("bt" suffix, type, ((int64_t)((c >> 11) << (64 - bits))) >> (64 - bits))

uint64_t rx_bit_strings(uint64_t a, uint64_t b, uint64_t c) {
    char* middle = (char*)(a + 128);
    uint64_t result = 0;
    char carry;
    BIT_STRINGS("", "q", uint64_t, 11);
    BIT_STRINGS("", "l", uint32_t, 10);
    BIT_STRINGS("", "w", uint16_t, 11);
    BIT_STRINGS("lock ", "q", uint64_t, 10);
    BIT_STRINGS("lock ", "l", uint32_t, 11);
    BIT_STRINGS("lock ", "w", uint16_t, 9);
    return result;
}

uint64_t rx_atomic_threads(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t* counters = (uint64_t*)a;
    uint32_t* lock = (uint32_t*)(a + 64);
    uint64_t* guarded = (uint64_t*)(a + 128);
    unsigned __int128* pair = (unsigned __int128*)(a + 192);
    for (uint64_t iteration = 0; iteration < b; ++iteration) {
        __atomic_fetch_add(&counters[0], 1, __ATOMIC_SEQ_CST);
        uint64_t seen = __atomic_load_n(&counters[1], __ATOMIC_RELAXED);
        while (!__atomic_compare_exchange_n(&counters[1], &seen, seen + c + 1, 1, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
        }
        __atomic_fetch_sub(&counters[2], 3, __ATOMIC_SEQ_CST);
        __atomic_fetch_xor(&counters[3], iteration * 0x9E3779B97F4A7C15ull, __ATOMIC_SEQ_CST);
        while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) != 0) {
            while (__atomic_load_n(lock, __ATOMIC_RELAXED) != 0) {
                _mm_pause();
            }
        }
        guarded[0] += 1;
        guarded[1] += guarded[0] & 7;
        __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
        unsigned __int128 old = *pair;
        while (!__sync_bool_compare_and_swap(pair, old, old + (((unsigned __int128)1 << 64) | 1))) old = *pair;
    }
    return 0;
}
