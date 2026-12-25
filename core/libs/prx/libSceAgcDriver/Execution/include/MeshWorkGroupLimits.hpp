#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHWORKGROUPLIMITS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHWORKGROUPLIMITS_HPP

#include "Recompiler.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vulkan/vulkan.h>

namespace AgcDriver {

inline void ApplyMeshWorkGroupLimits(VkPhysicalDeviceMeshShaderPropertiesEXT& limits, VkDriverId driver) {
    if (driver == VK_DRIVER_ID_AMD_PROPRIETARY || driver == VK_DRIVER_ID_AMD_OPEN_SOURCE) {
        limits.maxMeshWorkGroupCount[0] = std::min(limits.maxMeshWorkGroupCount[0], 65535u);
    }
}

inline std::uint32_t MeshOutputMemoryLimit(const ShaderRecompiler::MeshTargetLimits& limits, VkDriverId driver) {
    if (driver != VK_DRIVER_ID_MOLTENVK) return limits.maxOutputMemoryBytes;
    const auto componentBytes = static_cast<std::uint64_t>(limits.maxOutputComponents) * 4u * std::max(limits.maxOutputVertices, limits.maxOutputPrimitives);
    return std::max(limits.maxOutputMemoryBytes, static_cast<std::uint32_t>(std::min<std::uint64_t>(componentBytes, std::numeric_limits<std::uint32_t>::max())));
}

}

#endif
