#include "rx/Runtime.hpp"

#include <dlfcn.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

extern "C" __attribute__((weak)) unsigned char rx_guest_image[];

namespace {

using Native = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t);

enum class Input { Scalars, Bytes, Floats, Pointers, Threads };

struct Case {
    std::string name;
    Input input = Input::Scalars;
    std::string reference;
};

Case ParseCase(const std::string& text) {
    std::string argument = text;
    std::string reference;
    if (const auto equals = argument.find('='); equals != std::string::npos) {
        reference = argument.substr(equals + 1);
        argument = argument.substr(0, equals);
    }
    const auto colon = argument.find(':');
    Case test{argument.substr(0, colon), Input::Scalars, reference};
    if (colon == std::string::npos) return test;
    const std::string kind = argument.substr(colon + 1);
    if (kind == "bytes") test.input = Input::Bytes;
    else if (kind == "floats") test.input = Input::Floats;
    else if (kind == "pointers") test.input = Input::Pointers;
    else if (kind == "threads") test.input = Input::Threads;
    return test;
}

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

bool Supported(const std::string& feature) {
    __builtin_cpu_init();
    if (feature == "avx2") return __builtin_cpu_supports("avx2");
    if (feature == "fma") return __builtin_cpu_supports("fma");
    if (feature == "f16c") return __builtin_cpu_supports("f16c");
    if (feature == "bmi2") return __builtin_cpu_supports("bmi2");
    if (feature == "sse4.2") return __builtin_cpu_supports("sse4.2");
    if (feature == "avx") return __builtin_cpu_supports("avx");
    if (feature == "aes") return __builtin_cpu_supports("aes");
    if (feature == "pclmul") return __builtin_cpu_supports("pclmul");
    if (feature == "adx") return __builtin_cpu_supports("adx");
    return false;
}

constexpr int Skipped = 77;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <functions.so> <function[:bytes|:floats|:pointers]>...\n", argv[0]);
        return 2;
    }
    std::vector<Case> cases;
    for (int index = 2; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument.starts_with("--require=")) {
            std::size_t start = 10;
            while (start <= argument.size()) {
                const std::size_t comma = std::min(argument.find(',', start), argument.size());
                const std::string feature = argument.substr(start, comma - start);
                if (!Supported(feature)) {
                    std::printf("skipped: this CPU has no %s\n", feature.c_str());
                    return Skipped;
                }
                start = comma + 1;
            }
            continue;
        }
        cases.push_back(ParseCase(argument));
    }
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        std::fprintf(stderr, "cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    Dl_info info{};
    if (dladdr(dlsym(library, cases[0].name.c_str()), &info) == 0) {
        std::fprintf(stderr, "cannot find the load address of %s\n", argv[1]);
        return 1;
    }
    const std::uint64_t nativeBase = reinterpret_cast<std::uint64_t>(info.dli_fbase);
    if (rx_guest_image == nullptr) rx_module_base = nativeBase;

    std::mt19937_64 random(0x52580001);
    std::vector<std::uint8_t> stack(1 << 20);
    int failures = 0;
    std::size_t runs = 0;
    for (const auto& test : cases) {
        void* const symbol = dlsym(library, test.name.c_str());
        const auto native = reinterpret_cast<Native>(test.reference.empty() ? symbol : dlsym(library, test.reference.c_str()));
        const rx::GuestFunction recompiled = symbol != nullptr && native != nullptr ? rx_lookup(reinterpret_cast<std::uint64_t>(symbol) - nativeBase + rx_module_base) : nullptr;
        if (native == nullptr || recompiled == nullptr) {
            std::fprintf(stderr, "FAIL %s: missing %s\n", test.name.c_str(), native == nullptr ? "native function" : "translation");
            ++failures;
            continue;
        }
        if (test.input == Input::Threads) {
            constexpr int ThreadCount = 4;
            constexpr std::uint64_t Iterations = 20000;
            bool ok = true;
            for (int round = 0; round < 3 && ok; ++round) {
                std::vector<std::uint8_t> nativeBuffer(BufferSize, 0);
                std::vector<std::uint8_t> recompiledBuffer(BufferSize, 0);
                std::vector<std::thread> threads;
                for (int index = 0; index < ThreadCount; ++index) {
                    threads.emplace_back([&, index] { native(reinterpret_cast<std::uint64_t>(nativeBuffer.data()), Iterations, static_cast<std::uint64_t>(index)); });
                }
                for (auto& thread : threads) thread.join();
                threads.clear();
                bool stacksOk[ThreadCount] = {};
                for (int index = 0; index < ThreadCount; ++index) {
                    threads.emplace_back([&, index] {
                        std::vector<std::uint8_t> threadStack(1 << 20);
                        RunRecompiled(recompiled, reinterpret_cast<std::uint64_t>(recompiledBuffer.data()), Iterations, static_cast<std::uint64_t>(index), threadStack,
                            stacksOk[index]);
                    });
                }
                for (auto& thread : threads) thread.join();
                ++runs;
                for (const bool stackOk : stacksOk) ok = ok && stackOk;
                if (!ok || nativeBuffer != recompiledBuffer) {
                    std::size_t offset = 0;
                    while (offset < BufferSize && nativeBuffer[offset] == recompiledBuffer[offset]) ++offset;
                    std::fprintf(stderr, "FAIL %s with %d threads: %s at byte %zu\n", test.name.c_str(), ThreadCount, ok ? "memory differs" : "stack differs", offset);
                    ok = false;
                }
            }
            if (ok) std::printf("ok   %s (%d threads)\n", test.name.c_str(), ThreadCount);
            else ++failures;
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
            if (test.input != Input::Scalars) {
                nativeBuffer.resize(BufferSize);
                if (test.input == Input::Floats) {
                    for (std::size_t offset = 0; offset + 4 <= BufferSize; offset += 4) {
                        const float value = static_cast<float>(static_cast<std::int64_t>(random() % 2000001) - 1000000) / 1000.0f;
                        std::memcpy(nativeBuffer.data() + offset, &value, sizeof(value));
                    }
                } else {
                    for (auto& byte : nativeBuffer) byte = static_cast<std::uint8_t>(random() % 255 + 1);
                }
                recompiledBuffer = nativeBuffer;
                a = reinterpret_cast<std::uint64_t>(nativeBuffer.data());
                recompiledA = reinterpret_cast<std::uint64_t>(recompiledBuffer.data());
            }
            const std::uint64_t expected = native(a, b, c);
            bool stackOk = false;
            const std::uint64_t actual = RunRecompiled(recompiled, recompiledA, b, c, stack, stackOk);
            ++runs;
            bool buffersMatch = true;
            if (test.input != Input::Scalars && test.input != Input::Pointers) {
                buffersMatch = std::memcmp(nativeBuffer.data(), recompiledBuffer.data(), BufferSize) == 0;
            }
            if (actual != expected || !stackOk || !buffersMatch) {
                std::fprintf(stderr, "FAIL %s(0x%" PRIx64 ", 0x%" PRIx64 ", 0x%" PRIx64 "): native 0x%" PRIx64 ", recompiled 0x%" PRIx64 "%s%s\n", test.name.c_str(),
                    test.input == Input::Scalars ? a : 0, b, c, expected, actual, stackOk ? "" : ", stack or callee-saved registers differ",
                    buffersMatch ? "" : ", memory differs");
                if (!buffersMatch) {
                    std::size_t offset = 0;
                    while (offset < BufferSize && nativeBuffer[offset] == recompiledBuffer[offset]) ++offset;
                    std::uint32_t nativeWord = 0;
                    std::uint32_t recompiledWord = 0;
                    const std::size_t aligned = offset & ~std::size_t{3};
                    std::memcpy(&nativeWord, nativeBuffer.data() + aligned, sizeof(nativeWord));
                    std::memcpy(&recompiledWord, recompiledBuffer.data() + aligned, sizeof(recompiledWord));
                    std::fprintf(stderr, "     first difference at byte %zu: native 0x%08" PRIx32 ", recompiled 0x%08" PRIx32 "\n", offset, nativeWord, recompiledWord);
                }
                ++caseFailures;
            }
        }
        if (caseFailures == 0) std::printf("ok   %s\n", test.name.c_str());
        failures += caseFailures;
    }
    std::printf("%zu runs, %d failures\n", runs, failures);
    return failures == 0 ? 0 : 1;
}
