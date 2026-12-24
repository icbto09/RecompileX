#include "prx/libSceAgcDriver/Execution/include/Float16ArithmeticProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float16ConversionProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <spirv/unified1/spirv.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace AgcDriver {
namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 256;
constexpr std::uint32_t Inputs = 4;

struct Program {
    std::span<const std::uint32_t> code;
    std::uint32_t results = 0;
    bool singles = false;
};

alignas(256) constexpr std::array<std::uint32_t, 30> PackedCode{
    0x34020084u, 0x34060085u, 0x8f098c08u, 0x4a020209u, 0x8f0a8d08u, 0x4a06060au, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0xcc0f400au, 0x18020b04u,
    0xcc10400bu, 0x18020b04u,
    0xcc0e400cu, 0x1c1a0b04u,
    0xcc0f4a0du, 0x30020b04u,
    0xcc10c00eu, 0x18020d04u,
    0xcc0e330fu, 0x8c1a0b04u,
    0x7e200306u, 0x78200b04u,
    0xcc0ec011u, 0x3c1a0f04u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 45> ScalarCode{
    0x34020084u, 0x34060086u, 0x8f098c08u, 0x4a020209u, 0x8f0a8e08u, 0x4a06060au, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0x64140b04u,
    0x66160b04u,
    0x68180b04u,
    0x6a1a0b04u,
    0xd74b000eu, 0x041a0b04u,
    0xd74b980fu, 0x041a0b04u,
    0xd74b3110u, 0xc4160d04u,
    0x7e220306u, 0x6c220b04u,
    0x6e240b04u, 0x00003d55u,
    0x70260b04u, 0x00000001u,
    0xd74ba214u, 0x241a0b04u,
    0x662a08f2u,
    0xd5328116u, 0x20020b04u,
    0xd5350217u, 0x40020d04u,
    0xd5338018u, 0x00020b04u,
    0xd5340019u, 0x20020b04u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 13> NarrowCode{
    0x34020084u, 0x8f098c08u, 0x4a020209u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0x7e141504u,
    0x7e161505u,
    0x7e181506u,
    0x7e1a1507u,
    0xe0781000u, 0x80010a01u, 0xbf810000u,
};

const std::array<Program, 3> Programs{{{PackedCode, 8u, false}, {ScalarCode, 16u, false}, {NarrowCode, 4u, true}}};

constexpr std::array<std::uint32_t, 32> Halves{
    0x0000u, 0x8000u, 0x0001u, 0x8001u, 0x0002u, 0x0200u, 0x83ffu, 0x03ffu,
    0x0400u, 0x8400u, 0x0401u, 0x07ffu, 0x0800u, 0x1400u, 0x1401u, 0x2e66u,
    0x3555u, 0x37ffu, 0x3800u, 0x3801u, 0x3bffu, 0x3c00u, 0xbc00u, 0x3c01u,
    0x4248u, 0x7800u, 0x7bffu, 0xfbffu, 0x7c00u, 0xfc00u, 0x7e01u, 0xfd55u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::uint32_t Scatter(std::uint32_t value) {
    value = (value ^ (value >> 15u)) * 0x2c1b3c6du;
    value = (value ^ (value >> 12u)) * 0x297a2d39u;
    return value ^ (value >> 15u);
}

std::vector<std::uint32_t> HalfInputs() {
    constexpr std::uint32_t pairs = static_cast<std::uint32_t>(Halves.size() * Halves.size());
    std::vector<std::uint32_t> inputs;
    inputs.reserve(pairs * 16u * Inputs);
    for (std::uint32_t round = 0; round < 8u; ++round) {
        for (std::uint32_t pair = 0; pair < pairs; ++pair) {
            const auto a = Halves[pair % Halves.size()];
            const auto b = Halves[pair / Halves.size()];
            const auto c = Halves[Scatter(pair * 8u + round) % Halves.size()];
            const auto high = Scatter(pair * 8u + round + 0x10000u);
            inputs.insert(inputs.end(), {a | (high << 16u), b | (high & 0xffff0000u), c | (Halves[(high >> 8u) % Halves.size()] << 16u), high});
        }
        for (std::uint32_t pair = 0; pair < pairs; ++pair) {
            const auto seed = pair * 4u + round * pairs * 4u + 0x5a000000u;
            inputs.insert(inputs.end(), {Scatter(seed), Scatter(seed + 1u), Scatter(seed + 2u), Scatter(seed + 3u)});
        }
    }
    return inputs;
}

std::vector<std::uint32_t> SingleInputs() {
    auto inputs = Float16NarrowProbeInputs();
    inputs.resize((inputs.size() + Threads * Inputs - 1u) / (Threads * Inputs) * (Threads * Inputs), 0u);
    return inputs;
}

std::vector<std::uint32_t> Run(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::ShaderFloatMode& floatMode, std::span<const std::uint32_t> code, std::uint32_t results, std::span<const std::uint32_t> input) {
    const auto threads = static_cast<std::uint32_t>(input.size() / Inputs);
    std::vector<std::uint32_t> output(static_cast<std::size_t>(threads) * results, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto inputDescriptor = BufferDescriptor(input.data(), static_cast<std::uint32_t>(input.size_bytes()));
    const auto outputDescriptor = BufferDescriptor(output.data(), static_cast<std::uint32_t>(output.size() * 4u));
    std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = floatMode;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, threads / Threads, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    return output;
}

ShaderRecompiler::SpirvTarget Repaired(ShaderRecompiler::SpirvTarget target) {
    target.float16HostNans = false;
    target.float16WidenNans = false;
    target.float16NarrowNans = false;
    return target;
}

}

Float16ArithmeticProbeResult ProbeFloat16Arithmetic(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    Float16ArithmeticProbeResult result;
    std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
    std::erase_if(capabilities, [](const std::uint32_t capability) {
        return capability == spv::CapabilityFloat16 || capability == spv::CapabilityRoundingModeRTE || capability == spv::CapabilityDenormPreserve || capability == spv::CapabilityFMAKHR;
    });
    const auto native = Repaired(target);
    auto emulated = native;
    emulated.supportedCapabilities = capabilities;
    emulated.float16DenormPreserve = false;
    emulated.float32DenormPreserve = false;
    emulated.float64DenormPreserve = false;
    const auto halves = HalfInputs();
    const auto singles = SingleInputs();
    const std::array<ShaderRecompiler::ShaderFloatMode, 2> modes{ShaderRecompiler::ShaderFloatMode{0xf0u, true, false, false}, ShaderRecompiler::ShaderFloatMode{0xc0u, false, true, true}};
    for (const auto& mode : modes) {
        std::uint32_t firstResult = 0;
        for (const auto& program : Programs) {
            const auto& input = program.singles ? singles : halves;
            const auto expected = Run(device, emulated, mode, program.code, program.results, input);
            const auto actual = Run(device, native, mode, program.code, program.results, input);
            for (std::size_t index = 0; index < expected.size(); ++index) {
                ++result.compared;
                if (Float16LanesAgree(expected[index], actual[index])) continue;
                ++result.mismatches;
                if (result.first) continue;
                const auto row = index / program.results * Inputs;
                const auto lane = static_cast<std::uint32_t>(index % program.results);
                Float16ArithmeticMismatch mismatch{firstResult + lane, {input[row], input[row + 1u], input[row + 2u]}, expected[index], actual[index]};
                if (program.singles) mismatch.input = {input[row + lane], 0u, 0u};
                result.first = mismatch;
            }
            firstResult += program.results;
        }
    }
    return result;
}

}
