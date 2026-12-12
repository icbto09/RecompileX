#include "rx/Runtime.hpp"

#include <dlfcn.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

using Native = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t);

struct Case {
    const char* name;
    bool buffer;
};

constexpr Case Cases[] = {
    {"rx_arithmetic", false},
    {"rx_mixed_widths", false},
    {"rx_loop_sum", false},
    {"rx_gcd", false},
    {"rx_signed_division", false},
    {"rx_wide_multiply", false},
    {"rx_shifts", false},
    {"rx_switch", false},
    {"rx_fibonacci", false},
    {"rx_calls", false},
    {"rx_compare", false},
    {"rx_bits", false},
    {"rx_array_sum", true},
    {"rx_records", true},
    {"rx_string_length", true},
    {"rx_linked_list", true},
    {"rx_struct_copy", true},
    {"rx_carry_chain", false},
};

constexpr std::size_t BufferSize = 64 * 1024;
constexpr std::uint64_t ReturnSentinel = 0x5245544e52455421ull;

std::uint64_t Edge(std::mt19937_64& random) {
    static constexpr std::uint64_t Values[] = {0, 1, 2, 3, 7, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF,
        0x100000000ull, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFEull};
    if (random() % 4 == 0) return Values[random() % (sizeof(Values) / sizeof(Values[0]))];
    return random();
}

std::uint64_t RunRecompiled(rx::GuestFunction function, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::vector<std::uint8_t>& stack, bool& stackOk) {
    rx::GuestContext context{};
    context.mxcsr = 0x1F80;
    context.x87Control = 0x37F;
    const std::uint64_t top = (reinterpret_cast<std::uint64_t>(stack.data()) + stack.size()) & ~0xFull;
    context.gpr[rx::Rsp] = top - 8;
    rx::Store<std::uint64_t>(context.gpr[rx::Rsp], ReturnSentinel);
    context.gpr[rx::Rdi] = a;
    context.gpr[rx::Rsi] = b;
    context.gpr[rx::Rdx] = c;
    context.gpr[rx::Rbx] = 0x1111;
    context.gpr[rx::Rbp] = 0x2222;
    context.gpr[rx::R12] = 0x3333;
    context.gpr[rx::R13] = 0x4444;
    context.gpr[rx::R14] = 0x5555;
    context.gpr[rx::R15] = 0x6666;
    function(&context);
    stackOk = context.gpr[rx::Rsp] == top && context.gpr[rx::Rbx] == 0x1111 && context.gpr[rx::Rbp] == 0x2222 && context.gpr[rx::R12] == 0x3333 &&
        context.gpr[rx::R13] == 0x4444 && context.gpr[rx::R14] == 0x5555 && context.gpr[rx::R15] == 0x6666;
    return context.gpr[rx::Rax];
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <functions.so>\n", argv[0]);
        return 2;
    }
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        std::fprintf(stderr, "cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    Dl_info info{};
    if (dladdr(dlsym(library, Cases[0].name), &info) == 0) {
        std::fprintf(stderr, "cannot find the load address of %s\n", argv[1]);
        return 1;
    }
    rx_module_base = reinterpret_cast<std::uint64_t>(info.dli_fbase);

    std::mt19937_64 random(0x52580001);
    std::vector<std::uint8_t> stack(1 << 20);
    int failures = 0;
    std::size_t runs = 0;
    for (const auto& test : Cases) {
        const auto native = reinterpret_cast<Native>(dlsym(library, test.name));
        const rx::GuestFunction recompiled = native != nullptr ? rx_lookup(reinterpret_cast<std::uint64_t>(native)) : nullptr;
        if (native == nullptr || recompiled == nullptr) {
            std::fprintf(stderr, "FAIL %s: missing %s\n", test.name, native == nullptr ? "native function" : "translation");
            ++failures;
            continue;
        }
        int caseFailures = 0;
        for (int iteration = 0; iteration < 400 && caseFailures < 3; ++iteration) {
            std::uint64_t a = Edge(random);
            const std::uint64_t b = Edge(random);
            const std::uint64_t c = Edge(random);
            std::vector<std::uint8_t> nativeBuffer;
            std::vector<std::uint8_t> recompiledBuffer;
            std::uint64_t recompiledA = a;
            if (test.buffer) {
                nativeBuffer.resize(BufferSize);
                for (auto& byte : nativeBuffer) byte = static_cast<std::uint8_t>(random() % 255 + 1);
                recompiledBuffer = nativeBuffer;
                a = reinterpret_cast<std::uint64_t>(nativeBuffer.data());
                recompiledA = reinterpret_cast<std::uint64_t>(recompiledBuffer.data());
            }
            const std::uint64_t expected = native(a, b, c);
            bool stackOk = false;
            const std::uint64_t actual = RunRecompiled(recompiled, recompiledA, b, c, stack, stackOk);
            ++runs;
            bool buffersMatch = true;
            if (test.buffer && !nativeBuffer.empty()) {
                if (std::string(test.name) == "rx_linked_list") {
                    buffersMatch = true;
                } else {
                    buffersMatch = std::memcmp(nativeBuffer.data(), recompiledBuffer.data(), BufferSize) == 0;
                }
            }
            if (actual != expected || !stackOk || !buffersMatch) {
                std::fprintf(stderr, "FAIL %s(0x%" PRIx64 ", 0x%" PRIx64 ", 0x%" PRIx64 "): native 0x%" PRIx64 ", recompiled 0x%" PRIx64 "%s%s\n", test.name,
                    test.buffer ? 0 : a, b, c, expected, actual, stackOk ? "" : ", stack or callee-saved registers differ",
                    buffersMatch ? "" : ", memory differs");
                ++caseFailures;
            }
        }
        if (caseFailures == 0) std::printf("ok   %s\n", test.name);
        failures += caseFailures;
    }
    std::printf("%zu runs, %d failures\n", runs, failures);
    return failures == 0 ? 0 : 1;
}
