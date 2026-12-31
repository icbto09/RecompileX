#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MESHINTERFACETRIM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MESHINTERFACETRIM_HPP

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver::Graphics {

struct TrimmedMeshInterface {
    std::vector<std::uint32_t> mesh;
    std::vector<std::uint32_t> fragment;
    std::string kept;
};

[[nodiscard]] std::uint64_t MeshOutputBytes(std::span<const std::uint32_t> mesh);

[[nodiscard]] bool HasLooseMeshPosition(std::span<const std::uint32_t> mesh);

[[nodiscard]] std::uint64_t MeshOutputByteLimit(std::uint32_t reported);

[[nodiscard]] std::optional<TrimmedMeshInterface> TrimMeshInterface(std::span<const std::uint32_t> mesh, std::span<const std::uint32_t> fragment);

}

#endif
