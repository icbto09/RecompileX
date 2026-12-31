#include "Recompiler.hpp"
#include "SpirvBackend/SpirvOptimizer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MeshInterfaceTrim.hpp"
#include <array>
#include <cstdio>
#include <exception>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;
using AgcDriver::Graphics::MeshOutputBytes;
using AgcDriver::Graphics::TrimMeshInterface;

alignas(256) constexpr std::array<std::uint32_t, 104> MeshCode{
    0x8f6a9003, 0x94fe6ac1, 0xbf88000b, 0xd7650006, 0x000100c1, 0xd7660006, 0x00020cc1, 0x93ebff03,
    0x00040018, 0xd7460006, 0x04190c6b, 0x340c0c82, 0xd8340000, 0x00000506, 0xbf8cc07f, 0xbefe04c1,
    0xbf8a0000, 0x938dff02, 0x00090016, 0x9382ff03, 0x00040018, 0x938cff03, 0x00080008, 0xd7650009,
    0x000100c1, 0xd7660009, 0x000212c1, 0xd746000a, 0x04250c02, 0x7da8120c, 0xbf88002e, 0x361600ff,
    0x0000ffff, 0x2c180090, 0x361a02ff, 0x0000ffff, 0xd8d80000, 0x0b00000b, 0xd8d80000, 0x0c00000c,
    0xd8d80000, 0x0d00000d, 0xbf8cc07f, 0xe0382000, 0x8002100b, 0xe0382010, 0x8002140b, 0xe0382000,
    0x8002180c, 0xe0382010, 0x80021c0c, 0xe0382000, 0x8002200d, 0xe0382010, 0x8002240d, 0x161c1483,
    0x161e14ff, 0x00000060, 0xbf8c3f70, 0xdb7c0400, 0x0000100f, 0xdb7c0410, 0x0000140f, 0xdb7c0420,
    0x0000180f, 0xdb7c0430, 0x00001c0f, 0xdb7c0440, 0x0000200f, 0xdb7c0450, 0x0000240f, 0x4a501c81,
    0x4a521c82, 0x3450508a, 0x34525294, 0xd772002a, 0x04a6510e, 0xbf8cc07f, 0xbefe04c1, 0xbf8a0000,
    0x930e830d, 0xbf078002, 0xbf850003, 0x8f0f8c0d, 0x887c0f0e, 0xbf900009, 0x7da8140d, 0xbf880002,
    0xf8000941, 0x0000002a, 0xbefe04c1, 0x7da8140e, 0xbf88000a, 0x34561485, 0xdbfc0400, 0x2c00002b,
    0xdbfc0410, 0x3000002b, 0xbf8cc07f, 0xf80008cf, 0x2f2e2d2c, 0xf800020f, 0x33323130, 0xbf810000,
};

constexpr std::uint32_t InterpolateMove(std::uint32_t destination, std::uint32_t source, std::uint32_t component) {
    return 0xc8020000u | destination << 18u | component << 8u | source;
}

constexpr std::array<std::uint32_t, 3> BarycentricPixelCode{0xf800180fu, 0x01000100u, 0xbf810000u};
constexpr std::array<std::uint32_t, 7> TwoComponentPixelCode{InterpolateMove(2u, 2u, 1u), InterpolateMove(3u, 0u, 3u), InterpolateMove(4u, 1u, 1u), InterpolateMove(5u, 2u, 3u), 0xf800180fu, 0x05040302u, 0xbf810000u};
constexpr std::array<std::uint32_t, 7> FourComponentPixelCode{InterpolateMove(2u, 2u, 0u), InterpolateMove(3u, 0u, 1u), InterpolateMove(4u, 1u, 2u), InterpolateMove(5u, 2u, 3u), 0xf800180fu, 0x05040302u, 0xbf810000u};
constexpr std::array<std::uint32_t, 5> MixedPixelCode{InterpolateMove(2u, 1u, 2u), InterpolateMove(3u, 0u, 0u), 0xf800180fu, 0x03020100u, 0xbf810000u};
constexpr MeshConfiguration Subgroup{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u};
constexpr std::uint32_t VulkanVersion = 0x00401000u;
constexpr std::uint32_t SpirvVersion = 0x00010400u;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

SpirvTarget Target() {
    static constexpr std::array<std::string_view, 4> extensions{"SPV_KHR_storage_buffer_storage_class", "SPV_KHR_float_controls", "SPV_KHR_fma", "SPV_EXT_mesh_shader"};
    static const std::vector<std::uint32_t> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformVote, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformArithmetic, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityGroupNonUniformShuffleRelative, spv::CapabilityGroupNonUniformQuad, spv::CapabilitySignedZeroInfNanPreserve, spv::CapabilityFloat16, spv::CapabilityRoundingModeRTE, spv::CapabilityDenormPreserve, spv::CapabilityFMAKHR, 5283u, spv::CapabilityInt64, spv::CapabilityInt16, spv::CapabilityInt8, spv::CapabilityClipDistance, spv::CapabilityFragmentBarycentricKHR, spv::CapabilityVulkanMemoryModel};
    SpirvTarget target{};
    target.vulkanVersion = VulkanVersion;
    target.spirvVersion = SpirvVersion;
    target.subgroupSize = 32;
    target.bdaAbiVersion = 1;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    target.maxWorkgroupSize = {1024u, 1024u, 1024u};
    target.maxWorkgroupInvocations = 1024;
    target.maxWorkgroupSharedMemoryBytes = 32768;
    target.mesh = MeshTargetLimits{{1024u, 1024u, 1024u}, 1024u, 32760u, 256u, 512u, 124u, 32760u, 1u, 1u};
    return target;
}

struct Pair {
    RecompileResult mesh;
    RecompileResult pixel;
};

Pair Compile(std::span<const std::uint32_t> pixelCode) {
    const auto target = Target();
    const std::vector<std::uint32_t> meshUser{0, 0, 0, 0, 0x10000000u, 0, 3u, 0x01016facu, 0x20000000u, 32u << 16u, 3u, 0x01016facu};
    const std::array<MemoryRegion, 1> meshMemory{{{0x40000000u, std::as_bytes(std::span(MeshCode))}}};
    const GraphicsDrawParameters indices{0, 3, 0, 1};
    RecompileRequest mesh{{ShaderStage::Mesh, 0x40000000u, MeshCode, 0, {}}, {64u, 0, meshUser, std::nullopt, std::nullopt, ShaderVertexStageInfo{}, meshMemory}, target, {0, 0, 0, MeshDrawPushOffsetBytes}, GraphicsCompileContext{0, {}, Subgroup, std::nullopt, indices}};
    mesh.useCache = false;
    ShaderPixelStageInfo pixel{};
    pixel.interpolatorCount = 1;
    pixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter);
    pixel.hasPerspectiveCenterVgpr = true;
    pixel.executeOnNoop = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> none;
    const std::array<MemoryRegion, 1> pixelMemory{{{0x50000000u, std::as_bytes(pixelCode)}}};
    RecompileRequest fragment{{ShaderStage::Fragment, 0x50000000u, pixelCode, 0, {}}, {64u, 0, none, std::nullopt, pixel, std::nullopt, pixelMemory}, target, {0, 0, 0, MeshDrawPushOffsetBytes}, GraphicsCompileContext{0, {}, Subgroup, std::nullopt, indices}};
    fragment.useCache = false;
    Pair pair;
    pair.pixel = Recompile(fragment);
    Require(pair.pixel.barycentricEmulation.active, "the pixel shader does not emulate barycentrics");
    mesh.graphics->meshBarycentrics = MeshBarycentricLayoutOf(pair.pixel);
    pair.mesh = Recompile(mesh);
    return pair;
}

void Validate(std::span<const std::uint32_t> words) {
#if ANYPS5_ENABLE_SPIRV_TOOLS
    static_cast<void>(ValidateAndOptimizeSpirv(words, VulkanVersion, SpirvVersion, false, false));
#else
    static_cast<void>(words);
#endif
}

void Check(const std::string& name, std::span<const std::uint32_t> pixelCode, const std::string& kept, std::uint64_t before, std::uint64_t after) {
    const auto pair = Compile(pixelCode);
    const auto mesh = pair.mesh.spirv.Words();
    const auto pixel = pair.pixel.spirv.Words();
    Require(AgcDriver::Graphics::HasLooseMeshPosition(mesh), name + ": the translated position is not a variable of its own");
    Require(MeshOutputBytes(mesh) == before, name + ": the outputs take " + std::to_string(MeshOutputBytes(mesh)) + " bytes, expected " + std::to_string(before));
    const auto trimmed = TrimMeshInterface(mesh, pixel);
    Require(trimmed.has_value(), name + ": nothing was trimmed");
    Require(trimmed->kept == kept, name + ": kept " + trimmed->kept + ", expected " + kept);
    Require(AgcDriver::Graphics::HasLooseMeshPosition(trimmed->mesh), name + ": trimming hid the position variable");
    Require(MeshOutputBytes(trimmed->mesh) == after, name + ": the trimmed outputs take " + std::to_string(MeshOutputBytes(trimmed->mesh)) + " bytes, expected " + std::to_string(after));
    Validate(trimmed->mesh);
    Validate(trimmed->fragment);
    Require(!TrimMeshInterface(trimmed->mesh, trimmed->fragment), name + ": a trimmed interface was trimmed again");
    Require(!TrimMeshInterface(mesh, trimmed->fragment), name + ": a pixel shader with another interface was accepted");
}

}

int main() {
    try {
        Check("raw barycentrics", BarycentricPixelCode, "1:xyw", 608u, 608u);
        Check("two components", TwoComponentPixelCode, "0:x, 3:yw", 608u, 368u);
        Check("four components", FourComponentPixelCode, "0:x, 3:xyzw", 608u, 464u);
        Check("barycentrics and two components", MixedPixelCode, "1:xyw, 4:xz", 800u, 704u);
        Require(AgcDriver::Graphics::MeshOutputByteLimit(32760u) == 32760u, "the reported limit was changed");
        std::puts("mesh interface trim tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
