#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MESHVIEWPORT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MESHVIEWPORT_HPP

#include <string_view>
#include <vulkan/vulkan.h>

namespace AgcDriver::Graphics {

[[nodiscard]] inline bool LooseMeshPositionsInverted(VkDriverId driver, const char* setting) {
    if (setting != nullptr && *setting != '\0') return std::string_view(setting) != "0";
    return driver == VK_DRIVER_ID_MOLTENVK;
}

[[nodiscard]] constexpr VkViewport MirroredViewport(const VkViewport& viewport) {
    return {viewport.x, viewport.y + viewport.height, viewport.width, -viewport.height, viewport.minDepth, viewport.maxDepth};
}

}

#endif
