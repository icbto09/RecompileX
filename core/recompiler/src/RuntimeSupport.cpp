#include "rx/Runtime.hpp"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>

namespace rx {
namespace {

[[noreturn]] void Stop(GuestContext* context, const char* what, std::uint64_t address, std::uint64_t value) {
    std::fprintf(stderr, "rx: %s at guest 0x%" PRIx64 " (module offset 0x%" PRIx64 ") value 0x%" PRIx64 "\n", what, address, address - ModuleBaseOf(address), value);
    if (context != nullptr) {
        std::fprintf(stderr, "rx: rsp 0x%" PRIx64 " rax 0x%" PRIx64 " rdi 0x%" PRIx64 " rsi 0x%" PRIx64 "\n", context->gpr[Rsp], context->gpr[Rax],
            context->gpr[Rdi], context->gpr[Rsi]);
    }
    std::abort();
}

}

void Unimplemented(GuestContext* context, std::uint64_t address, const char* instruction) {
    std::fprintf(stderr, "rx: no translation for \"%s\"\n", instruction);
    Stop(context, "unimplemented instruction", address, 0);
}

void DivideError(GuestContext* context, std::uint64_t address) {
    Stop(context, "divide error", address, 0);
}

void UnknownTarget(GuestContext* context, std::uint64_t address, std::uint64_t target) {
    Stop(context, "branch to code with no translation", address, target);
}

}
