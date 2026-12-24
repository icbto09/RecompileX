#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT16ARITHMETICPROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT16ARITHMETICPROBE_HPP

#include "Recompiler.hpp"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>

namespace AgcDriver {

class VulkanDevice;

struct Float16ArithmeticMismatch {
    std::uint32_t result = 0;
    std::array<std::uint32_t, 3> input{};
    std::uint32_t emulated = 0;
    std::uint32_t native = 0;
};

struct Float16ArithmeticProbeResult {
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
    std::optional<Float16ArithmeticMismatch> first;
};

inline bool Float16PreserveNeedsProbe(VkDriverId driver, VkBool32 denormPreserve) {
    return driver == VK_DRIVER_ID_MOLTENVK && denormPreserve != VK_TRUE;
}

inline bool Float16LanesAgree(std::uint32_t expected, std::uint32_t actual) {
    for (const std::uint32_t shift : {0u, 16u}) {
        const std::uint32_t left = (expected >> shift) & 0xffffu;
        const std::uint32_t right = (actual >> shift) & 0xffffu;
        if (left != right && ((left & 0x7fffu) <= 0x7c00u || (right & 0x7fffu) <= 0x7c00u)) return false;
    }
    return true;
}

Float16ArithmeticProbeResult ProbeFloat16Arithmetic(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);

}

#endif
