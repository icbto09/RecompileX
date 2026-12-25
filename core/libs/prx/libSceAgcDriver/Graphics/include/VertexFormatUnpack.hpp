#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_VERTEXFORMATUNPACK_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_VERTEXFORMATUNPACK_HPP

#include <cstdint>
#include <span>
#include <vector>
#include <vulkan/vulkan.h>

namespace AgcDriver::Graphics {

struct PackedVertexInput {
    std::uint32_t location;
    VkFormat format;
};

[[nodiscard]] constexpr bool PackedVertexFormat(VkFormat format) {
    return format == VK_FORMAT_A2B10G10R10_USCALED_PACK32 || format == VK_FORMAT_A2B10G10R10_SSCALED_PACK32 || format == VK_FORMAT_A2B10G10R10_UINT_PACK32 || format == VK_FORMAT_A2B10G10R10_SINT_PACK32;
}

[[nodiscard]] std::vector<std::uint32_t> UnpackVertexInputs(std::span<const std::uint32_t> vertex, std::span<const PackedVertexInput> inputs);

}

#endif
