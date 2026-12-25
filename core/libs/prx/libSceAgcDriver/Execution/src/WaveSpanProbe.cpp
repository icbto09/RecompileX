#include "prx/libSceAgcDriver/Execution/include/WaveSpanProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace AgcDriver {
namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Stride = 16;
constexpr std::uint32_t Words = 14;
constexpr std::uint32_t Repeats = 4;

alignas(256) constexpr std::array<std::uint32_t, 77> Code{
    0x36020081u, 0x7d8a0280u, 0x7e14026au, 0x7e16026bu, 0xe0702000u, 0x80010a00u, 0xe0702004u, 0x80010b00u,
    0x360200a0u, 0x7d8a0280u, 0x7e14026au, 0x7e16026bu, 0xe0702008u, 0x80010a00u, 0xe070200cu, 0x80010b00u,
    0x7d8800a8u, 0x7e14026au, 0x7e16026bu, 0xe0702010u, 0x80010a00u, 0xe0702014u, 0x80010b00u, 0x2c040083u,
    0x3a040500u, 0x36040481u, 0x7d8a0480u, 0x7e14026au, 0x7e16026bu, 0xe0702018u, 0x80010a00u, 0xe070201cu,
    0x80010b00u, 0x7e020280u, 0x7e180280u, 0x7e1a0280u, 0xbe880380u, 0x34020281u, 0x3a020300u, 0x3a020208u,
    0x36040284u, 0x7d8a0480u, 0x7e14026au, 0x7e16026bu, 0x34181881u, 0x3a18190au, 0x341a1a81u, 0x3a1a1b0bu,
    0x80088108u, 0xbf078608u, 0xbf85fff2u, 0xe0702020u, 0x80010c00u, 0xe0702024u, 0x80010d00u, 0x34060081u,
    0xbe8b03a5u, 0xd7600009u, 0x00001703u, 0x3a080009u, 0x360a08bfu, 0x7d880a94u, 0x7e14026au, 0x7e16026bu,
    0xe0702028u, 0x80010a00u, 0xe070202cu, 0x80010b00u, 0x360c0882u, 0x7d8a0c80u, 0x7e14026au, 0x7e16026bu,
    0xe0702030u, 0x80010a00u, 0xe0702034u, 0x80010b00u, 0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | ((Stride * 4u) << 16u), Lanes, 0x11016facu};
}

template <typename Predicate>
std::uint64_t Ballot(Predicate&& predicate) {
    std::uint64_t mask = 0;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        if (predicate(lane)) mask |= std::uint64_t{1} << lane;
    }
    return mask;
}

std::array<std::uint32_t, Words> Expected() {
    std::array<std::uint32_t, Words> words{};
    const auto put = [&](std::uint32_t index, std::uint64_t mask) {
        words[index] = static_cast<std::uint32_t>(mask);
        words[index + 1u] = static_cast<std::uint32_t>(mask >> 32u);
    };
    put(0, Ballot([](std::uint32_t lane) { return (lane & 1u) != 0; }));
    put(2, Ballot([](std::uint32_t lane) { return (lane & 32u) != 0; }));
    put(4, Ballot([](std::uint32_t lane) { return lane < 40u; }));
    put(6, Ballot([](std::uint32_t lane) { return (((lane >> 3u) ^ lane) & 1u) != 0; }));
    std::array<std::uint32_t, Lanes> mixed{};
    for (std::uint32_t round = 0; round < 6u; ++round) {
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) mixed[lane] = (mixed[lane] << 1u) ^ lane ^ round;
        const auto mask = Ballot([&](std::uint32_t lane) { return (mixed[lane] & 4u) != 0; });
        words[8] = (words[8] << 1u) ^ static_cast<std::uint32_t>(mask);
        words[9] = (words[9] << 1u) ^ static_cast<std::uint32_t>(mask >> 32u);
    }
    constexpr std::uint32_t shuffled = 37u << 1u;
    put(10, Ballot([](std::uint32_t lane) { return ((lane ^ shuffled) & 63u) < 20u; }));
    put(12, Ballot([](std::uint32_t lane) { return ((lane ^ shuffled) & 2u) != 0; }));
    return words;
}

}

WaveSpanProbeResult ProbeWaveSpan(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    std::vector<std::uint32_t> output(Lanes * Stride);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto descriptor = BufferDescriptor(output.data());
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code{Code};
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, Lanes * 2u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    auto program = ShaderRecompiler::Recompile(request);
    if (!device.ComputeFullSubgroups()) program.fullSubgroups = false;
    const auto expected = Expected();
    WaveSpanProbeResult result;
    for (std::uint32_t repeat = 0; repeat < Repeats; ++repeat) {
        std::ranges::fill(output, 0xdeadbeefu);
        device.Dispatch(program, 1, 1, 1, {}, address);
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            for (std::uint32_t word = 0; word < Words; ++word) {
                const auto actual = output[lane * Stride + word];
                ++result.compared;
                if (actual == expected[word]) continue;
                if (result.mismatches++ == 0u) result = {result.mismatches, result.compared, lane, word, expected[word], actual};
            }
        }
    }
    return result;
}

}
