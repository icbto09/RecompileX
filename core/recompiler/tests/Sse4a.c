#include <stdint.h>

static uint64_t Mask(unsigned length) {
    return length == 0 ? ~(uint64_t)0 : ((uint64_t)1 << length) - 1;
}

static uint64_t Insert(uint64_t destination, uint64_t source, unsigned length, unsigned index) {
    const uint64_t mask = Mask(length);
    return (destination & ~(mask << index)) | ((source & mask) << index);
}

static uint64_t Extract(uint64_t source, unsigned length, unsigned index) {
    return (source >> index) & Mask(length);
}

static uint64_t Fields(uint64_t c) {
    const unsigned length = (unsigned)(c & 63);
    const unsigned index = (unsigned)((c >> 8) % (length == 0 ? 1 : 65 - length));
    return length | ((uint64_t)index << 8);
}

uint64_t rx_sse4a_reference(uint64_t a, uint64_t b, uint64_t c) {
    const uint64_t fields = Fields(c);
    const unsigned length = (unsigned)(fields & 63);
    const unsigned index = (unsigned)(fields >> 8);
    const uint64_t inserted = Insert(a, b, 32, 24);
    const uint64_t extracted = Extract(a, 20, 12);
    const uint64_t insertedVariable = Insert(a, b, length, index);
    const uint64_t extractedVariable = Extract(b, length, index);
    return inserted ^ (extracted * 3) ^ (insertedVariable * 5) ^ (extractedVariable * 7) ^ (c * 11) ^ ((uint64_t)(uint32_t)c << 9);
}

uint64_t rx_sse4a(uint64_t a, uint64_t b, uint64_t c) {
    const uint64_t fields = Fields(c);
    uint64_t inserted;
    uint64_t extracted;
    uint64_t insertedVariable;
    uint64_t extractedVariable;
    __asm__ volatile("movq %1, %%xmm1\n\tmovq %2, %%xmm0\n\t.byte 0xF2, 0x0F, 0x78, 0xC8, 0x20, 0x18\n\tmovq %%xmm1, %0"
        : "=r"(inserted) : "r"(a), "r"(b) : "xmm0", "xmm1");
    __asm__ volatile("movq %1, %%xmm1\n\t.byte 0x66, 0x0F, 0x78, 0xC1, 0x14, 0x0C\n\tmovq %%xmm1, %0"
        : "=r"(extracted) : "r"(a) : "xmm1");
    __asm__ volatile("movq %1, %%xmm1\n\tmovq %2, %%xmm0\n\tmovq %3, %%xmm2\n\tpunpcklqdq %%xmm2, %%xmm0\n\t.byte 0xF2, 0x0F, 0x79, 0xC8\n\tmovq %%xmm1, %0"
        : "=r"(insertedVariable) : "r"(a), "r"(b), "r"(fields) : "xmm0", "xmm1", "xmm2");
    __asm__ volatile("movq %1, %%xmm1\n\tmovq %2, %%xmm0\n\t.byte 0x66, 0x0F, 0x79, 0xC8\n\tmovq %%xmm1, %0"
        : "=r"(extractedVariable) : "r"(b), "r"(fields) : "xmm0", "xmm1");
    uint64_t stored = 0;
    uint32_t narrow = 0;
    __asm__ volatile("movq %2, %%xmm1\n\tmovntsd %%xmm1, %0\n\tmovntss %%xmm1, %1" : "=m"(stored), "=m"(narrow) : "r"(c) : "xmm1");
    return inserted ^ (extracted * 3) ^ (insertedVariable * 5) ^ (extractedVariable * 7) ^ (stored * 11) ^ ((uint64_t)narrow << 9);
}
