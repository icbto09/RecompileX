#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_MEMORY_CAPTUREDRUN_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_MEMORY_CAPTUREDRUN_HPP

#include "Recompiler.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"

#include <cstddef>
#include <span>

namespace AgcDriver::DriverDetail {

struct CapturedRun {
    std::size_t last = 0;
    GuestMemory::Compare outcome = GuestMemory::Compare::Equal;
};

CapturedRun CompareCapturedRun(std::span<const ShaderRecompiler::MemoryRegion> regions, std::size_t first, std::size_t end, std::span<Graphics::GuestMemorySnapshot> compared = {});

}

#endif
