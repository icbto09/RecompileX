#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WAVESPANPROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_WAVESPANPROBE_HPP

#include "Recompiler.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace AgcDriver {

class VulkanDevice;

struct WaveSpanProbeResult {
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
    std::uint32_t lane = 0;
    std::uint32_t word = 0;
    std::uint32_t expected = 0;
    std::uint32_t actual = 0;
};

inline bool WaveSpanNeedsProbe(VkDriverId driver, std::uint32_t subgroupSize, std::uint32_t maxSubgroupSize, VkShaderStageFlags requiredSizeStages) {
    return driver == VK_DRIVER_ID_MOLTENVK && subgroupSize == 32u && maxSubgroupSize == 32u && (requiredSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) == 0;
}

WaveSpanProbeResult ProbeWaveSpan(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);

}

#endif
