#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SharedAtomicOrder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "TestEnvironment.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::OrderSharedAtomics;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 256;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Keys = 8;
constexpr std::uint32_t Counters = 128;
constexpr std::uint32_t Inactive = 0xffffffffu;
constexpr std::size_t BlockBytes = 65536;

alignas(256) constexpr std::array<std::uint32_t, 32> Code{
    0x7e0c0280u, 0x360e00ffu, 0x0000007fu, 0x340e0e82u, 0xd8340000u, 0x00000607u, 0xbf8c0000u, 0xbf8a0000u,
    0x2c020086u, 0x16040100u, 0x2c040482u, 0x36040487u, 0xd76f0001u, 0x04090701u, 0x34020282u, 0x4a060081u,
    0xd8800000u, 0x04000301u, 0xbf8c0000u, 0x340a0082u, 0xe0701000u, 0x80010405u, 0x7e0802c1u, 0x36100085u,
    0x7daa1084u, 0xd8800100u, 0x04000301u, 0xbf8c0000u, 0xbefe04c1u, 0xe0701400u, 0x80010405u, 0xbf810000u,
};

ShaderRecompiler::RecompileResult Translate(const AgcDriver::VulkanDevice& device, const std::uint32_t* output) {
    const auto address = reinterpret_cast<std::uintptr_t>(output);
    const std::vector<std::uint32_t> userData{0u, 0u, 0u, 0u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), Threads * 2u * 4u, 0x31016facu};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, Counters, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::uint32_t KeyOf(std::uint32_t thread) {
    return ((thread * thread) >> 2u) % Keys;
}

bool ActiveInSecond(std::uint32_t thread) {
    return (thread & 5u) != 4u;
}

template <typename TActive>
std::uint32_t CountBefore(std::uint32_t thread, TActive&& active) {
    std::uint32_t before = 0;
    for (std::uint32_t lower = thread / Lanes * Lanes; lower < thread; ++lower) {
        if (active(lower) && KeyOf(lower) == KeyOf(thread)) before += lower + 1u;
    }
    return before;
}

void RequireLaneOrder(const std::uint32_t* output) {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto first = CountBefore(thread, [](std::uint32_t) { return true; });
        Require(output[thread] == first, "shared atomic order: thread " + std::to_string(thread) + " counted " + std::to_string(output[thread]) + ", expected " + std::to_string(first));
        const auto second = ActiveInSecond(thread) ? CountBefore(thread, ActiveInSecond) : Inactive;
        Require(output[Threads + thread] == second, "shared atomic order: thread " + std::to_string(thread) + " counted " + std::to_string(output[Threads + thread]) + " beside inactive lanes, expected " + std::to_string(second));
    }
}

void RequireModule(const ShaderRecompiler::RecompileResult& result) {
    const auto ordered = OrderSharedAtomics(result.spirv.Words());
    Require(ordered.has_value(), "shared atomic order: the counters of the translated program were not found");
    std::size_t calls = 0;
    std::size_t atomics = 0;
    std::size_t cursor = 5;
    for (; cursor < ordered->words.size(); cursor += ordered->words[cursor] >> 16u) {
        const auto length = ordered->words[cursor] >> 16u;
        Require(length != 0u && length <= ordered->words.size() - cursor, "shared atomic order: the module is cut off");
        const auto opcode = ordered->words[cursor] & 0xffffu;
        atomics += opcode == spv::OpAtomicIAdd ? 1u : 0u;
        calls += opcode == spv::OpFunctionCall ? 1u : 0u;
    }
    Require(calls >= ordered->atomics, "shared atomic order: " + std::to_string(calls) + " calls replace " + std::to_string(ordered->atomics) + " counters");
    Require(atomics >= 1u && atomics < 1u + ordered->atomics, "shared atomic order: " + std::to_string(atomics) + " atomics are left for " + std::to_string(ordered->atomics) + " counters");
}

void RequireUnchangedWithoutResults() {
    const std::array<std::uint32_t, 5> header{spv::MagicNumber, 0x10300u, 0u, 100u, 0u};
    std::vector<std::uint32_t> words(header.begin(), header.end());
    const auto add = [&](spv::Op opcode, std::initializer_list<std::uint32_t> operands) {
        words.push_back(static_cast<std::uint32_t>((operands.size() + 1u) << 16u) | static_cast<std::uint32_t>(opcode));
        words.insert(words.end(), operands);
    };
    add(spv::OpTypeInt, {41u, 32u, 0u});
    add(spv::OpTypePointer, {42u, spv::StorageClassWorkgroup, 41u});
    add(spv::OpTypePointer, {43u, spv::StorageClassStorageBuffer, 41u});
    add(spv::OpVariable, {44u, 45u, spv::StorageClassWorkgroup});
    add(spv::OpVariable, {46u, 47u, spv::StorageClassStorageBuffer});
    add(spv::OpAccessChain, {42u, 48u, 45u, 49u});
    add(spv::OpAccessChain, {43u, 50u, 47u, 49u});
    add(spv::OpAtomicIAdd, {41u, 51u, 48u, 52u, 53u, 54u});
    add(spv::OpAtomicIAdd, {41u, 55u, 50u, 52u, 53u, 54u});
    add(spv::OpIAdd, {41u, 56u, 55u, 55u});
    Require(!OrderSharedAtomics(words).has_value(), "shared atomic order: a counter whose result nothing reads, or one in a buffer, was changed");
    add(spv::OpIAdd, {41u, 57u, 51u, 55u});
    const auto ordered = OrderSharedAtomics(words);
    Require(ordered.has_value() && ordered->atomics == 1u, "shared atomic order: a counter whose result is read was not found");
    words.pop_back();
    Require(!OrderSharedAtomics(words).has_value(), "shared atomic order: a module that is cut off was changed");
}

}

int main() {
    try {
        setenv("APS5_ORDERED_SHARED_ATOMICS", "1", 1);
        RequireUnchangedWithoutResults();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* output = static_cast<std::uint32_t*>(::operator new(BlockBytes, std::align_val_t{BlockBytes}));
        std::fill_n(output, Threads * 2u, 0xdeadbeefu);
        auto* mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsAdd_nid_postfix(mutation, output, BlockBytes, true, true, true);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        bool failed = false;
        try {
            const auto result = Translate(*device, output);
            RequireModule(result);
            device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
            device->WaitIdle();
            RequireLaneOrder(output);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            failed = true;
        }
        mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsRemove_nid_postfix(mutation, output);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        ::operator delete(output, std::align_val_t{BlockBytes});
        if (failed) return 1;
        std::puts("shared atomic order tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
