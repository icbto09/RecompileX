#include <stddef.h>
#include <stdint.h>

#define TEST

TEST uint64_t rx_arithmetic(uint64_t a, uint64_t b, uint64_t c) {
    return (a + b * 3) - (c ^ (a >> 7)) + (b << 3);
}

TEST uint64_t rx_mixed_widths(uint64_t a, uint64_t b, uint64_t c) {
    uint8_t small = (uint8_t)a + (uint8_t)b;
    uint16_t middle = (uint16_t)(b * 7) - (uint16_t)c;
    uint32_t word = (uint32_t)a * (uint32_t)c + small;
    int8_t signedSmall = (int8_t)(small ^ 0x5a);
    return ((uint64_t)word << 16) ^ middle ^ (uint64_t)(int64_t)signedSmall;
}

TEST uint64_t rx_loop_sum(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t total = 0;
    uint64_t count = (a & 1023) + 1;
    for (uint64_t index = 0; index < count; ++index) {
        if ((index ^ b) & 4) total += index * c;
        else total -= index + (b >> (index & 15));
    }
    return total;
}

TEST uint64_t rx_gcd(uint64_t a, uint64_t b, uint64_t c) {
    (void)c;
    a |= 1;
    b |= 1;
    while (b != 0) {
        const uint64_t next = a % b;
        a = b;
        b = next;
    }
    return a;
}

TEST uint64_t rx_signed_division(uint64_t a, uint64_t b, uint64_t c) {
    const int64_t dividend = (int64_t)a;
    int64_t divisor = (int64_t)(b | 1);
    if (dividend == INT64_MIN && divisor == -1) divisor = 3;
    const int32_t small = (int32_t)c;
    int32_t smallDivisor = (int32_t)(b >> 32) | 1;
    if (small == INT32_MIN && smallDivisor == -1) smallDivisor = 5;
    return (uint64_t)(dividend / divisor) + (uint64_t)(dividend % divisor) * 31 + (uint64_t)(int64_t)(small / smallDivisor) +
        (uint64_t)(int64_t)(small % smallDivisor);
}

TEST uint64_t rx_wide_multiply(uint64_t a, uint64_t b, uint64_t c) {
    const unsigned __int128 product = (unsigned __int128)a * b;
    const __int128 signedProduct = (__int128)(int64_t)b * (int64_t)c;
    return (uint64_t)(product >> 64) ^ (uint64_t)product ^ (uint64_t)((unsigned __int128)signedProduct >> 64);
}

TEST uint64_t rx_shifts(uint64_t a, uint64_t b, uint64_t c) {
    const unsigned count = (unsigned)(b & 63);
    const uint64_t rotated = (a << count) | (a >> ((64 - count) & 63));
    const int64_t arithmetic = (int64_t)c >> (count & 31);
    const uint32_t narrow = (uint32_t)a >> (count & 31);
    return rotated ^ (uint64_t)arithmetic ^ narrow;
}

TEST uint64_t rx_switch(uint64_t a, uint64_t b, uint64_t c) {
    switch (a % 12) {
    case 0: return b + c;
    case 1: return b - c;
    case 2: return b * c;
    case 3: return b ^ c;
    case 4: return b | c;
    case 5: return b & c;
    case 6: return b << (c & 31);
    case 7: return b >> (c & 31);
    case 8: return ~b;
    case 9: return -c;
    case 10: return b + 12345;
    default: return c * 77;
    }
}

TEST uint64_t rx_fibonacci(uint64_t a, uint64_t b, uint64_t c) {
    (void)b;
    (void)c;
    const uint64_t n = a % 18;
    if (n < 2) return n;
    return rx_fibonacci(n - 1, 0, 0) + rx_fibonacci(n - 2, 0, 0);
}

static uint64_t helper_mix(uint64_t value, uint64_t key) {
    value ^= key;
    value *= 0x9E3779B97F4A7C15ull;
    return value ^ (value >> 29);
}

TEST uint64_t rx_calls(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t value = a;
    for (int round = 0; round < 4; ++round) value = helper_mix(value, b + (uint64_t)round) + c;
    return value;
}

TEST uint64_t rx_compare(uint64_t a, uint64_t b, uint64_t c) {
    const int64_t left = (int64_t)a;
    const int64_t right = (int64_t)b;
    uint64_t mask = 0;
    mask |= (uint64_t)(left < right) << 0;
    mask |= (uint64_t)(left <= right) << 1;
    mask |= (uint64_t)(a < b) << 2;
    mask |= (uint64_t)(a >= b) << 3;
    mask |= (uint64_t)(left == right) << 4;
    mask |= (uint64_t)((int32_t)c > 0) << 5;
    const uint64_t smallest = left < right ? a : b;
    const uint64_t largest = a > c ? a : c;
    return mask ^ smallest ^ (largest << 7);
}

TEST uint64_t rx_bits(uint64_t a, uint64_t b, uint64_t c) {
    const uint64_t value = a | 1;
    const uint64_t other = b | (1ull << 63);
    return (uint64_t)__builtin_ctzll(value) + ((uint64_t)__builtin_clzll(other) << 8) + ((uint64_t)__builtin_bswap64(c) ^ __builtin_bswap32((uint32_t)a));
}

TEST uint64_t rx_array_sum(uint64_t a, uint64_t b, uint64_t c) {
    const uint32_t* values = (const uint32_t*)a;
    const size_t count = (size_t)(b % 64);
    uint64_t total = c;
    for (size_t index = 0; index < count; ++index) total += values[index] * (index + 1);
    return total;
}

struct Record {
    uint64_t key;
    uint32_t value;
    uint16_t tag;
    uint8_t flags;
    int8_t delta;
};

TEST uint64_t rx_records(uint64_t a, uint64_t b, uint64_t c) {
    struct Record* records = (struct Record*)a;
    const size_t count = (size_t)(b % 16) + 1;
    uint64_t checksum = 0;
    for (size_t index = 0; index < count; ++index) {
        records[index].value += (uint32_t)c;
        records[index].tag ^= (uint16_t)index;
        records[index].flags |= 0x80;
        records[index].delta = (int8_t)(records[index].delta - 3);
        checksum += records[index].key + records[index].value + records[index].delta;
    }
    return checksum;
}

TEST uint64_t rx_string_length(uint64_t a, uint64_t b, uint64_t c) {
    (void)c;
    char* text = (char*)a;
    text[b % 200] = 0;
    uint64_t length = 0;
    while (text[length] != 0) ++length;
    return length;
}

struct Node {
    struct Node* next;
    uint64_t value;
};

TEST uint64_t rx_linked_list(uint64_t a, uint64_t b, uint64_t c) {
    struct Node* nodes = (struct Node*)a;
    const size_t count = (size_t)(b % 30) + 2;
    for (size_t index = 0; index + 1 < count; ++index) nodes[index].next = &nodes[(index * 7 + 1) % count];
    nodes[count - 1].next = 0;
    uint64_t total = 0;
    size_t steps = 0;
    for (struct Node* node = nodes; node != 0 && steps < 64; node = node->next, ++steps) total = total * 31 + (node->value ^ c);
    return total;
}

struct Pair {
    uint64_t first;
    uint64_t second;
    uint64_t third;
    uint64_t fourth;
};

TEST uint64_t rx_struct_copy(uint64_t a, uint64_t b, uint64_t c) {
    struct Pair* pairs = (struct Pair*)a;
    const size_t from = (size_t)(b % 8);
    const size_t to = (size_t)(c % 8);
    struct Pair copy = pairs[from];
    copy.second ^= c;
    pairs[to] = copy;
    return pairs[to].first + pairs[to].second;
}

TEST uint64_t rx_carry_chain(uint64_t a, uint64_t b, uint64_t c) {
    unsigned __int128 left = ((unsigned __int128)a << 64) | b;
    unsigned __int128 right = ((unsigned __int128)c << 64) | (a ^ b);
    const unsigned __int128 sum = left + right;
    const unsigned __int128 difference = left - right;
    return (uint64_t)(sum >> 64) ^ (uint64_t)sum ^ (uint64_t)(difference >> 64) ^ (uint64_t)difference;
}

TEST uint64_t rx_double_shift(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t wide = a;
    uint32_t narrow = (uint32_t)a;
    uint16_t small = (uint16_t)a;
    char carry;
    char zero;
    char sign;
    char overflow;
    uint64_t result = 0;
    __asm__("test %4, %4\n\tshldq %%cl, %4, %0" : "+r"(wide), "=@ccc"(carry), "=@ccz"(zero), "=@ccs"(sign) : "r"(b), "c"((uint8_t)c) : "cc");
    result ^= wide ^ ((uint64_t)(carry | (zero << 1) | (sign << 2)) << 60);
    __asm__("test %4, %4\n\tshrdl %%cl, %4, %0" : "+r"(narrow), "=@ccc"(carry), "=@ccz"(zero), "=@ccs"(sign) : "r"((uint32_t)b), "c"((uint8_t)(c >> 8)) : "cc");
    result += narrow ^ ((uint64_t)(carry | (zero << 1) | (sign << 2)) << 40);
    __asm__("shrdq $1, %3, %0" : "+r"(wide), "=@ccc"(carry), "=@cco"(overflow) : "r"(c) : "cc");
    result ^= wide ^ ((uint64_t)(carry | (overflow << 1)) << 50);
    __asm__("shldl $1, %3, %0" : "+r"(narrow), "=@ccc"(carry), "=@cco"(overflow) : "r"((uint32_t)c) : "cc");
    result += narrow ^ ((uint64_t)(carry | (overflow << 1)) << 30);
    __asm__("shldw $7, %3, %0" : "+r"(small), "=@ccc"(carry), "=@ccz"(zero) : "r"((uint16_t)b) : "cc");
    result ^= ((uint64_t)small << 8) ^ ((uint64_t)(carry | (zero << 1)) << 20);
    __asm__("shrdq $63, %3, %0" : "+r"(wide), "=@ccc"(carry), "=@ccs"(sign) : "r"(b) : "cc");
    result += wide ^ ((uint64_t)(carry | (sign << 1)) << 24);
    return result;
}

TEST uint64_t rx_strings(uint64_t a, uint64_t b, uint64_t c) {
    uint8_t* buffer = (uint8_t*)a;
    uint64_t result = 0;
    uint64_t count = 16 + (b % 64);
    uint8_t* destination = buffer + 512;
    const uint8_t* source = buffer;
    __asm__ volatile("rep movsb" : "+D"(destination), "+S"(source), "+c"(count) : : "memory");
    result ^= (uint64_t)(destination - buffer) + count;
    count = 8 + (c % 16);
    destination = buffer + 1024 + 3;
    source = buffer + 1024;
    __asm__ volatile("rep movsb" : "+D"(destination), "+S"(source), "+c"(count) : : "memory");
    count = 5 + (b % 7);
    uint64_t* quadDestination = (uint64_t*)(buffer + 2048);
    const uint64_t* quadSource = (const uint64_t*)(buffer + 64);
    __asm__ volatile("rep movsq" : "+D"(quadDestination), "+S"(quadSource), "+c"(count) : : "memory");
    count = 3 + (c % 9);
    uint32_t* wordDestination = (uint32_t*)(buffer + 3000);
    __asm__ volatile("rep stosl" : "+D"(wordDestination), "+c"(count) : "a"((uint32_t)b) : "memory");
    count = 10 + (b % 5);
    destination = buffer + 3500;
    __asm__ volatile("rep stosb" : "+D"(destination), "+c"(count) : "a"((uint8_t)c) : "memory");
    buffer[4000 + (c % 40)] = 0;
    for (int index = 0; index < 40; ++index) if (buffer[4000 + index] == 0 && index != (int)(c % 40)) buffer[4000 + index] = 1;
    count = ~0ull;
    destination = buffer + 4000;
    char zero;
    __asm__ volatile("repne scasb" : "+D"(destination), "+c"(count), "=@ccz"(zero) : "a"(0) : "memory", "cc");
    result += (uint64_t)(destination - buffer) * 3 + ~count + zero;
    for (int index = 0; index < 32; ++index) buffer[5000 + index] = buffer[5100 + index];
    buffer[5000 + (b % 32)] ^= (uint8_t)(1 + (c & 1));
    count = 32;
    destination = buffer + 5000;
    source = buffer + 5100;
    char below;
    __asm__ volatile("repe cmpsb" : "+D"(destination), "+S"(source), "+c"(count), "=@ccz"(zero), "=@ccb"(below) : : "memory", "cc");
    result ^= (count << 8) ^ ((uint64_t)zero << 20) ^ ((uint64_t)below << 21) ^ (uint64_t)(destination - buffer);
    count = 0;
    destination = buffer + 6000;
    source = buffer + 6100;
    __asm__ volatile("cmp %4, %4\n\trepe cmpsq" : "+D"(destination), "+S"(source), "+c"(count), "=@ccz"(zero) : "r"(a) : "memory", "cc");
    result += zero;
    source = buffer + 7000;
    uint64_t loaded;
    __asm__ volatile("lodsq\n\tlodsw" : "+S"(source), "=a"(loaded) : : "memory");
    result ^= loaded ^ (uint64_t)(source - buffer);
    destination = buffer + 7100;
    __asm__ volatile("stosw\n\tmovsl" : "+D"(destination), "+S"(source) : "a"((uint16_t)c) : "memory");
    uint64_t checksum = 0;
    for (int index = 0; index < 8192; ++index) checksum = checksum * 131 + buffer[index];
    return result ^ checksum;
}

TEST uint64_t rx_struct_copies(uint64_t a, uint64_t b, uint64_t c) {
    struct Block {
        uint64_t values[24];
    };
    struct Block* blocks = (struct Block*)a;
    struct Block copy = blocks[b % 8];
    copy.values[c % 24] ^= c;
    blocks[(b + 1) % 8] = copy;
    struct Block cleared = {0};
    cleared.values[3] = b;
    blocks[(c + 2) % 8] = cleared;
    uint64_t sum = 0;
    for (int index = 0; index < 24; ++index) sum = sum * 3 + blocks[(b + 1) % 8].values[index] + blocks[(c + 2) % 8].values[index];
    return sum;
}

TEST uint64_t rx_cpu_state(uint64_t a, uint64_t b, uint64_t c) {
    uint32_t saved;
    __asm__ volatile("stmxcsr %0" : "=m"(saved));
    const uint32_t wanted = 0x1F80u | ((uint32_t)(b & 3) << 13) | (uint32_t)((c & 1) << 15);
    __asm__ volatile("ldmxcsr %0" : : "m"(wanted));
    uint32_t read;
    __asm__ volatile("stmxcsr %0" : "=m"(read));
    __asm__ volatile("ldmxcsr %0" : : "m"(saved));
    uint16_t control;
    __asm__ volatile("fnstcw %0" : "=m"(control));
    const uint16_t changed = (uint16_t)((control & ~0x0C00u) | ((a & 3) << 10));
    __asm__ volatile("fldcw %0" : : "m"(changed));
    uint16_t controlRead;
    __asm__ volatile("fnstcw %0" : "=m"(controlRead));
    __asm__ volatile("fldcw %0" : : "m"(control));
    uint32_t eax = 0;
    uint32_t ebx;
    uint32_t ecx = 0;
    uint32_t edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    const uint64_t vendorOk = (ebx == 0x68747541u || ebx == 0x756E6547u) && eax >= 7;
    uint32_t leaf1 = 1;
    uint32_t features;
    uint32_t zero = 0;
    __asm__ volatile("cpuid" : "+a"(leaf1), "=b"(ebx), "+c"(zero), "=d"(features));
    const uint64_t sse2 = (features >> 26) & 1;
    uint32_t low;
    uint32_t high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
    const uint64_t first = ((uint64_t)high << 32) | low;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
    const uint64_t second = ((uint64_t)high << 32) | low;
    return (uint64_t)read ^ ((uint64_t)controlRead << 32) ^ (vendorOk << 50) ^ (sse2 << 51) ^ ((uint64_t)(second >= first) << 52);
}
