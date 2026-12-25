#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryBudget.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

void clear(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

bool holds(const char* cache, std::uint64_t bytes, std::uint64_t expected) {
    if (bytes == expected) return true;
    std::fprintf(stderr, "the default %s cache is %llu bytes, not %llu\n", cache, static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(expected));
    return false;
}

}

int main(int argc, char** argv) {
    clear("APS5_DISPATCH_CACHE_BYTES");
    clear("APS5_DRAW_CACHE_BYTES");
    constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
    const bool limited = argc == 2 && std::string_view(argv[1]) == "--limited";
    if (limited) AgcDriver::Graphics::OverrideProcessMemoryLeftForTest(4096u * MiB);
    using AgcDriver::DriverDetail::Driver;
    const bool dispatches = holds("dispatch", Driver::DispatchCacheBytes(), (limited ? 64u : 1024u) * MiB);
    const bool draws = holds("draw", Driver::DrawCacheBytes(), (limited ? 64u : 256u) * MiB);
    if (!dispatches || !draws) return 1;
    std::printf("The default dispatch and draw caches fit %s\n", limited ? "a process with a memory limit" : "a process without a memory limit");
    return 0;
}
