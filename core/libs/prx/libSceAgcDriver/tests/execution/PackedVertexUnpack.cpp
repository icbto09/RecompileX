#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "PackedUnpackColor_frag.h"
#include "PackedUnpackFloat_vert.h"
#include "PackedUnpackSint_vert.h"
#include "PackedUnpackUint_vert.h"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64u;
constexpr std::uint32_t Records = Width * Width;
alignas(256) std::array<std::uint32_t, Records> Vertices;
alignas(256) std::array<std::array<float, 4>, Records> Pixels;

std::uint32_t Word(std::uint32_t index) {
    return (index & 1023u) | (((index * 17u + 511u) & 1023u) << 10u) | (((index * 73u + 512u) & 1023u) << 20u) | ((index >> 10u) << 30u);
}

float Component(std::uint32_t word, std::uint32_t channel, bool isSigned) {
    const auto bits = channel == 3u ? 2u : 10u;
    const auto value = (word >> (10u * channel)) & ((1u << bits) - 1u);
    return isSigned && (value >> (bits - 1u)) != 0u ? static_cast<float>(value) - static_cast<float>(1u << bits) : static_cast<float>(value);
}

ShaderRecompiler::RecompileResult Shader(std::span<const std::uint32_t> words, std::uint64_t id) {
    ShaderRecompiler::RecompileResult result;
    result.spirv = std::vector<std::uint32_t>(words.begin(), words.end());
    result.variantId = id;
    return result;
}

struct Format {
    std::uint32_t guest;
    std::span<const std::uint32_t> vertex;
    bool isSigned;
};

void Check(AgcDriver::VulkanDevice& device, const Format& format) {
    const auto address = reinterpret_cast<std::uintptr_t>(Vertices.data());
    auto vertex = Shader(format.vertex, format.guest);
    ShaderRecompiler::VertexAttribute attribute{};
    attribute.components = 4u;
    attribute.resource.fields = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) | (4u << 16u), Records, (1u << 24u) | (format.guest << 12u) | 0xfacu};
    vertex.vertexAttributes = {attribute};
    auto pixel = Shader(PACKEDUNPACKCOLOR_FRAG_SPV, 1u);
    const std::array shaders{CompiledShader{ShaderStage::Vertex, &vertex, 0}, CompiledShader{ShaderStage::Fragment, &pixel, 0}};
    State state{};
    state.stages.path = ShaderPath::Vertex;
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Width}, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(Pixels), 0xe4u, ColorTileMode::Linear, 16u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Width};
    state.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    state.vertexPoints = true;
    state.viewport = {0, 0, Width, Width, 0, 1};
    state.scissor = {{0, 0}, {Width, Width}};
    state.blend.colorWriteMask = 15u;
    state.blends = {state.blend};
    for (std::uint32_t index = 0; index < Records; ++index) Vertices[index] = Word(index);
    std::ranges::fill(Pixels, std::array{-9999.0f, -9999.0f, -9999.0f, -9999.0f});
    device.Draw(state, {0, Records, 0, 1, 0, false}, shaders);
    device.WaitIdle();
    for (std::uint32_t index = 0; index < Records; ++index) {
        for (std::uint32_t channel = 0; channel < 4u; ++channel) {
            const auto expected = Component(Word(index), channel, format.isSigned);
            Require(Pixels[index][channel] == expected, "packed vertex format " + std::to_string(format.guest) + ", vertex " + std::to_string(index) + ", component " + std::to_string(channel) + ": expected " + std::to_string(expected) + ", saw " + std::to_string(Pixels[index][channel]));
        }
    }
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_UNPACK_VERTEX_FORMATS", "1");
#else
        setenv("APS5_UNPACK_VERTEX_FORMATS", "1", 1);
#endif
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::array<Format, 4> formats{{
            {52u, PACKEDUNPACKFLOAT_VERT_SPV, false},
            {53u, PACKEDUNPACKFLOAT_VERT_SPV, true},
            {54u, PACKEDUNPACKUINT_VERT_SPV, false},
            {55u, PACKEDUNPACKSINT_VERT_SPV, true},
        }};
        for (const auto& format : formats) Check(*device, format);
        std::cout << "packed vertex unpack tests passed for " << formats.size() << " formats\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
