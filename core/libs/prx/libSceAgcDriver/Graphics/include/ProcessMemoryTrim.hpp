#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PROCESSMEMORYTRIM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PROCESSMEMORYTRIM_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <chrono>
#include <cstdint>

namespace AgcDriver::Graphics {

class ProcessMemoryTrim {
public:
    std::uint64_t ReleaseIdle(const Context& context, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    std::uint64_t ReleaseHeap(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

private:
    std::chrono::steady_clock::time_point idleReleased{};
    std::chrono::steady_clock::time_point heapReleased{};
    std::chrono::steady_clock::time_point reported{};
    std::uint64_t imageBytes = 0;
    std::uint64_t bufferBytes = 0;
};

}

#endif
