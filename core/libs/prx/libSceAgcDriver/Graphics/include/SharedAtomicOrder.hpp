#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHAREDATOMICORDER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHAREDATOMICORDER_HPP

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace AgcDriver::Graphics {

struct OrderedModule {
    std::vector<std::uint32_t> words;
    std::size_t atomics = 0;
};

bool OrdersSharedAtomics();
std::optional<OrderedModule> OrderSharedAtomics(std::span<const std::uint32_t> spirv);

}

#endif
