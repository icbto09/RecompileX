#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GpuPace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "TestEnvironment.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <set>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::FindWaiting;
using AgcDriver::Graphics::GpuPace;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::Waiting;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t RowGroups = 48;
constexpr std::uint32_t Groups = RowGroups * 12u;
constexpr std::size_t BlockBytes = 262144;
constexpr int MostDispatches = 200;

alignas(256) constexpr std::array<std::uint32_t, 10> CountCode{0x930bb009u, 0x800b080bu, 0x8f0c880bu, 0x34020082u, 0x4a02020cu, 0x800b810bu, 0x7e04020bu, 0xe0c81000u, 0x80010201u, 0xbf810000u};

alignas(256) constexpr std::array<std::uint32_t, 8> LoopCode{0xb00b0003u, 0x7e040281u, 0xe0c84000u, 0x80010200u, 0x808b810bu, 0xbf07800bu, 0xbf85fffbu, 0xbf810000u};

constexpr std::uint32_t ChainGroups = 200;
constexpr std::size_t ArgumentsOffset = 49152;
alignas(256) constexpr std::array<std::uint32_t, 18> ChainCode{0x8f0c8808u, 0x34020082u, 0x4a02020cu, 0x7e040280u, 0xbf068008u, 0xbf850007u, 0x4a0602ffu, 0xffffff00u, 0xe030d000u, 0x80010203u, 0xbf8c3f70u, 0x7da40480u, 0xbf89fffbu, 0xbefe04c1u, 0x4a040481u, 0xe0705000u, 0x80010201u, 0xbf810000u};

std::uint64_t Program() {
    return reinterpret_cast<std::uintptr_t>(CountCode.data());
}

std::vector<std::uint32_t> CounterData(const std::uint32_t* counters) {
    const auto address = reinterpret_cast<std::uintptr_t>(counters);
    return {0u, 0u, 0u, 0u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), Groups * Threads * 4u, 0x31016facu};
}

ShaderRecompiler::RecompileResult Translate(const AgcDriver::VulkanDevice& device, const std::vector<std::uint32_t>& userData, std::span<const std::uint32_t> code) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {true, true, true}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, const std::uint32_t* counters, std::uint32_t x, std::uint32_t y) {
    static const auto result = Translate(device, CounterData(counters), CountCode);
    device.Dispatch(result, x, y, 1, {}, Program());
}

void RequireWaitingFound(const AgcDriver::VulkanDevice& device, const std::uint32_t* counters) {
    Require(FindWaiting(Translate(device, CounterData(counters), LoopCode).spirv.Words()) == Waiting::WorkList, "dispatch parts: a translated loop over an atomic was not found");
    Require(FindWaiting(Translate(device, CounterData(counters), CountCode).spirv.Words()) == Waiting::None, "dispatch parts: a translated atomic outside of a loop counts as a loop");
}

void RunChain(AgcDriver::VulkanDevice& device, std::uint32_t* values, bool indirect) {
    static const auto result = Translate(device, CounterData(values), ChainCode);
    Require(FindWaiting(result.spirv.Words()) == Waiting::Chain, "dispatch parts: a translated wait for the group before was not found");
    const auto program = reinterpret_cast<std::uintptr_t>(ChainCode.data());
    std::memset(values, 0, BlockBytes);
    if (indirect) {
        const std::array<std::uint32_t, 3> groups{ChainGroups, 1u, 1u};
        std::memcpy(values + ArgumentsOffset, groups.data(), sizeof(groups));
        const auto outcome = device.DispatchIndirect(result, reinterpret_cast<std::uintptr_t>(values + ArgumentsOffset), {}, program);
        Require(outcome.cpuReason != 0, "dispatch parts: the size of an indirect chain was left to the GPU");
    } else {
        device.Dispatch(result, ChainGroups, 1, 1, {}, program);
    }
    device.WaitIdle();
    for (std::uint32_t group = 0; group < ChainGroups; ++group) {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto value = values[group * Threads + thread];
            Require(value == group + 1u, "dispatch parts: thread " + std::to_string(thread) + " of group " + std::to_string(group) + (indirect ? " of the indirect chain" : " of the chain") + " stored " + std::to_string(value));
        }
    }
}

void RequireCounts(const std::uint32_t* counters, std::uint32_t x, std::uint32_t y, std::uint32_t runs, const std::string& what) {
    for (std::uint32_t group = 0; group < Groups; ++group) {
        const bool ran = group % RowGroups < x && group / RowGroups < y;
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto count = counters[group * Threads + thread];
            const auto expected = ran ? (group + 1u) * runs : 0u;
            Require(count == expected, "dispatch parts: thread " + std::to_string(thread) + " of group " + std::to_string(group) + " counted " + std::to_string(count) + " " + what + ", expected " + std::to_string(expected));
        }
    }
}

std::set<std::uint32_t> RunWithEveryPartCount(AgcDriver::VulkanDevice& device, std::uint32_t* counters) {
    std::set<std::uint32_t> seen;
    for (int run = 0; run < MostDispatches && seen.size() < GpuPace::PartCounts.size(); ++run) {
        const std::uint32_t x = run % 2 == 0 ? RowGroups : 9u;
        const std::uint32_t y = 12u;
        const auto parts = Recorder::Active() != nullptr ? Recorder::Active()->DispatchParts({Program(), x, y, 1u}) : 1u;
        std::memset(counters, 0, BlockBytes);
        Run(device, counters, x, y);
        device.WaitIdle();
        RequireCounts(counters, x, y, 1u, "in " + std::to_string(parts) + " parts");
        seen.insert(parts);
    }
    return seen;
}

void RunTogether(AgcDriver::VulkanDevice& device, std::uint32_t* counters) {
    constexpr std::uint32_t Runs = 6;
    std::memset(counters, 0, BlockBytes);
    for (std::uint32_t run = 0; run < Runs; ++run) Run(device, counters, RowGroups, 12u);
    device.WaitIdle();
    RequireCounts(counters, RowGroups, 12u, Runs, "over " + std::to_string(Runs) + " dispatches in a row");
}

}

int main() {
    try {
        setenv("APS5_SLOW_BATCH_MS", "1", 1);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* counters = static_cast<std::uint32_t*>(::operator new(BlockBytes, std::align_val_t{BlockBytes}));
        std::memset(counters, 0, BlockBytes);
        auto* mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsAdd_nid_postfix(mutation, counters, BlockBytes, true, true, true);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        bool failed = false;
        std::size_t tried = 0;
        try {
            RequireWaitingFound(*device, counters);
            tried = RunWithEveryPartCount(*device, counters).size();
            RunTogether(*device, counters);
            RunChain(*device, counters, false);
            RunChain(*device, counters, true);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            failed = true;
        }
        mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsRemove_nid_postfix(mutation, counters);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        ::operator delete(counters, std::align_val_t{BlockBytes});
        if (failed) return 1;
        if (tried < GpuPace::PartCounts.size()) {
            std::printf("skipped, the device ran the dispatch too fast to time it: %zu of %zu part counts were tried\n", tried, GpuPace::PartCounts.size());
            return VulkanTestSkipped;
        }
        std::puts("dispatch parts tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
