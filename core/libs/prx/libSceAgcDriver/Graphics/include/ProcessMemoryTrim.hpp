#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PROCESSMEMORYTRIM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PROCESSMEMORYTRIM_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <chrono>
#include <cstdint>

namespace AgcDriver::Graphics {

class TextureAsideSchedule {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::uint64_t WorthReturning = 64ull << 20u;
    static constexpr auto Interval = std::chrono::seconds(10);
    static constexpr auto LongestInterval = std::chrono::seconds(160);
    static constexpr auto UrgentInterval = std::chrono::seconds(2);

    bool Due(Clock::time_point now) const { return now >= next; }
    void Done(Clock::time_point now, std::uint64_t kept, bool urgent);

private:
    Clock::time_point next{};
    Clock::duration interval{};
};

class ProcessMemoryTrim {
public:
    std::uint64_t ReleaseIdle(const Context& context, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    std::uint64_t ReleaseHeap(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

private:
    std::uint64_t returnEmpty(std::chrono::steady_clock::time_point now);
    std::uint64_t setTexturesAside(std::chrono::steady_clock::time_point now, bool urgent);

    std::chrono::steady_clock::time_point idleReleased{};
    std::chrono::steady_clock::time_point heapReleased{};
    std::chrono::steady_clock::time_point reported{};
    std::chrono::steady_clock::time_point emptyNext{};
    std::chrono::steady_clock::duration emptyInterval{};
    TextureAsideSchedule aside;
    std::chrono::steady_clock::time_point gpuChecked{};
    std::uint64_t imageBytes = 0;
    std::uint64_t bufferBytes = 0;
};

}

#endif
