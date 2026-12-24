#include <immintrin.h>
#include <stdint.h>

uint64_t rx_aes(uint64_t a, uint64_t b, uint64_t c) {
    __m128i* blocks = (__m128i*)a;
    __m128i state = _mm_xor_si128(_mm_loadu_si128(blocks), _mm_set_epi64x((int64_t)b, (int64_t)c));
    __m128i key = _mm_loadu_si128(blocks + 1);
    state = _mm_aesenc_si128(state, key);
    state = _mm_aesenc_si128(state, _mm_loadu_si128(blocks + 2));
    _mm_storeu_si128(blocks + 3, _mm_aesenclast_si128(state, key));
    state = _mm_aesdec_si128(state, _mm_aesimc_si128(key));
    state = _mm_aesdec_si128(state, _mm_loadu_si128(blocks + 4));
    _mm_storeu_si128(blocks + 5, _mm_aesdeclast_si128(state, key));
    _mm_storeu_si128(blocks + 6, _mm_aeskeygenassist_si128(state, 1));
    _mm_storeu_si128(blocks + 7, _mm_aeskeygenassist_si128(_mm_loadu_si128(blocks + 2), 0x36));
    _mm_storeu_si128(blocks + 8, _mm_aesimc_si128(_mm_loadu_si128(blocks + 4)));
    return (uint64_t)_mm_cvtsi128_si64(state);
}

uint64_t rx_carryless(uint64_t a, uint64_t b, uint64_t c) {
    __m128i* blocks = (__m128i*)a;
    const __m128i left = _mm_xor_si128(_mm_loadu_si128(blocks), _mm_set_epi64x((int64_t)b, (int64_t)c));
    const __m128i right = _mm_loadu_si128(blocks + 1);
    _mm_storeu_si128(blocks + 2, _mm_clmulepi64_si128(left, right, 0x00));
    _mm_storeu_si128(blocks + 3, _mm_clmulepi64_si128(left, right, 0x01));
    _mm_storeu_si128(blocks + 4, _mm_clmulepi64_si128(left, right, 0x10));
    _mm_storeu_si128(blocks + 5, _mm_clmulepi64_si128(left, _mm_loadu_si128(blocks + 6), 0x11));
    return 0;
}

uint64_t rx_checksum(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t sum = b;
    uint32_t narrow = (uint32_t)c;
    __asm__ volatile("crc32q %1, %0" : "+r"(sum) : "r"(c));
    __asm__ volatile("crc32q %1, %0" : "+r"(sum) : "m"(*(uint64_t*)a));
    __asm__ volatile("crc32b %b1, %q0" : "+r"(sum) : "r"(b));
    __asm__ volatile("crc32l %1, %0" : "+r"(narrow) : "r"((uint32_t)b));
    __asm__ volatile("crc32w %1, %0" : "+r"(narrow) : "m"(*(uint16_t*)(a + 9)));
    __asm__ volatile("crc32b %1, %0" : "+r"(narrow) : "m"(*(uint8_t*)(a + 13)));
    return sum ^ (uint64_t)narrow << 32;
}

uint64_t rx_carry_chains(uint64_t a, uint64_t b, uint64_t c) {
    const uint64_t* source = (const uint64_t*)a;
    uint64_t first = b;
    uint64_t second = c;
    uint32_t third = (uint32_t)(b >> 32);
    uint32_t fourth = (uint32_t)(c >> 32);
    uint64_t flags;
    __asm__ volatile("xorl %%eax, %%eax\n\tadcxq %6, %0\n\tadoxq %5, %1\n\tadcxl %k5, %2\n\tadoxl %k6, %3\n\tadcxq %7, %1\n\tadoxq %8, %0\n\t"
                     "setc %%al\n\tseto %%ah\n\tcld\n\tmovq %%rax, %4"
        : "+r"(first), "+r"(second), "+r"(third), "+r"(fourth), "=&r"(flags) : "r"(b), "r"(c), "m"(source[0]), "m"(source[1]) : "rax", "cc");
    return first ^ second << 1 ^ (uint64_t)third << 17 ^ (uint64_t)fourth << 5 ^ flags << 40;
}
