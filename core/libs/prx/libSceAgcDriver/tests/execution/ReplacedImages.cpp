#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RuntimeSwitch;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;
namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;

constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t Unit = 65536;
constexpr std::size_t DataBytes = 4 * Unit;
constexpr std::size_t BlockBytes = DataBytes + Unit;
constexpr std::size_t KeyStride = 4096;
constexpr std::uint32_t RowTexels = 32;
constexpr std::uint8_t UncompressedKey = 0xff;

struct Surface {
    std::size_t offset;
    std::uint32_t width;
    std::uint32_t height;
    std::size_t keys;
};

constexpr std::array<Surface, 4> Surfaces{{
    {0, 256, 256, 1},
    {Unit, 128, 128, 2},
    {2 * Unit, 256, 128, 3},
    {0, 128, 100, 0},
}};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreRowsCode{
    0x7e020211, 0x8f128510, 0x4a000012, 0x7e04020c, 0xf0201108, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> LoadRowCode{
    0x7e020280, 0xf0001108, 0x00010300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000,
};

alignas(256) std::array<std::uint32_t, RowTexels> Output{};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "replaced images: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint8_t* block, const Surface& surface) {
    const auto address = AddressOf(block + surface.offset);
    std::array<std::uint32_t, 8> words{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((surface.width - 1u) & 3u) << 30u),
        ((surface.width - 1u) >> 2u) | ((surface.height - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
    if (surface.keys != 0) {
        const auto keys = AddressOf(block + DataBytes + surface.keys * KeyStride) >> 8u;
        words[6] = (1u << 21u) | static_cast<std::uint32_t>((keys & 0xffu) << 24u);
        words[7] = static_cast<std::uint32_t>(keys >> 8u);
    }
    return words;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

bool Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, std::uint32_t columns, std::uint32_t rows) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{RowTexels, 1, 1}, 0u, {true, true, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    ShaderRecompiler::ImageOverwriteDispatch grid{};
    grid.groups = {columns, rows, 1};
    std::copy(userData.begin(), userData.end(), grid.userData.begin());
    grid.userCount = static_cast<std::uint32_t>(userData.size());
    const AgcDriver::Graphics::OverwriteDispatchScope scope(&grid);
    device.Dispatch(result, columns, rows, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    return std::ranges::any_of(result.bindings, [](const auto& binding) { return std::ranges::any_of(binding.imageOverwrites, [](const auto& proof) { return proof.proved; }); });
}

bool Store(AgcDriver::VulkanDevice& device, const std::uint8_t* block, const Surface& surface, std::uint32_t rows, std::uint32_t value) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(block, surface);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    userData[12] = value;
    return Dispatch(device, StoreRowsCode, userData, surface.width / RowTexels, rows);
}

std::array<std::uint32_t, RowTexels> Load(AgcDriver::VulkanDevice& device, const std::uint8_t* block, const Surface& surface) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const auto texture = TextureDescriptor(block, surface);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    static_cast<void>(Dispatch(device, LoadRowCode, userData, 1, 1));
    device.WaitIdle();
    return Output;
}

struct Outcome {
    std::vector<std::uint32_t> loads;
    std::vector<std::uint8_t> memory;
    std::uint64_t orderedRefreshes = 0;
};

Outcome Run(AgcDriver::VulkanDevice& device, std::uint32_t seed, bool replaced) {
    RuntimeSwitches::Assign(RuntimeSwitch::ProvenOverwrite, replaced);
    GuestBlock block;
    const auto base = AddressOf(block.Data());
    for (std::size_t word = 0; word < DataBytes / 4u; ++word) reinterpret_cast<std::uint32_t*>(block.Data())[word] = static_cast<std::uint32_t>(word * 0x9e3779b1u);
    std::fill_n(block.Data() + DataBytes, Unit, UncompressedKey);
    AgcDriver::GuestMemory::CollectWrites(base, BlockBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Outcome outcome;
    std::mt19937 random(seed);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(StorageTexture::TakeOrderedSkipCounts());
        for (std::uint32_t step = 0; step < 24; ++step) {
            const auto& surface = Surfaces[random() % Surfaces.size()];
            const auto action = random() % 8u;
            if (action == 0) {
                const auto row = Load(device, block.Data(), surface);
                outcome.loads.insert(outcome.loads.end(), row.begin(), row.end());
            } else {
                const bool whole = action != 1;
                const bool proved = Store(device, block.Data(), surface, whole ? surface.height : surface.height / 2u, (seed << 16u) | (step + 1u));
                Require(proved, "replaced images: the store of every row carries no proof");
                if (action == 2) device.WaitIdle();
            }
        }
        outcome.orderedRefreshes = StorageTexture::TakeOrderedSkipCounts().refreshes;
        StorageTexture::FlushPending(base, BlockBytes, nullptr, "test");
        device.WaitIdle();
    }
    outcome.memory.assign(block.Data(), block.Data() + BlockBytes);
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    return outcome;
}

void ReplacementDropsPendingImages(AgcDriver::VulkanDevice& device) {
    GuestBlock block;
    const auto base = AddressOf(block.Data());
    std::fill_n(block.Data(), DataBytes, std::uint8_t{0x55});
    std::fill_n(block.Data() + DataBytes, Unit, UncompressedKey);
    AgcDriver::GuestMemory::CollectWrites(base, BlockBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto& large = Surfaces[0];
    const auto& small = Surfaces[1];
    const auto pendingSmall = [&] { return StorageTexture::FindPending(base + small.offset, Unit) != nullptr; };
    for (const bool replaced : {false, true}) {
        const std::string where = replaced ? "replaced images, on: " : "replaced images, off: ";
        RuntimeSwitches::Assign(RuntimeSwitch::ProvenOverwrite, replaced);
        static_cast<void>(Store(device, block.Data(), small, small.height, 0x11111111u));
        Require(pendingSmall(), where + "the small image is not pending");
        device.WaitIdle();
        const auto before = *reinterpret_cast<const std::uint32_t*>(block.Data() + small.offset);
        static_cast<void>(Store(device, block.Data(), large, large.height, 0x22222222u));
        Require(!pendingSmall(), where + "the small image is still pending beneath the large one");
        device.WaitIdle();
        const auto after = *reinterpret_cast<const std::uint32_t*>(block.Data() + small.offset);
        Require((after == before) == replaced, where + "memory holds " + std::to_string(after) + " after " + std::to_string(before));
        StorageTexture::FlushPending(base, BlockBytes, nullptr, "test");
        device.WaitIdle();
        const auto* words = reinterpret_cast<const std::uint32_t*>(block.Data());
        Require(std::all_of(words, words + DataBytes / 4u, [](std::uint32_t word) { return word == 0x22222222u; }), where + "memory does not hold the large image");
        std::fill_n(block.Data(), DataBytes, std::uint8_t{0x55});
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestAllocations::Mutation().Add(Output.data(), sizeof(Output), true, true, true);
        ReplacementDropsPendingImages(*device);
        const std::uint32_t seeds = argc > 1 ? static_cast<std::uint32_t>(std::stoul(argv[1])) : 24u;
        std::uint64_t ordered = 0;
        for (std::uint32_t seed = 1; seed <= seeds; ++seed) {
            const auto expected = Run(*device, seed, false);
            const auto actual = Run(*device, seed, true);
            ordered += expected.orderedRefreshes + actual.orderedRefreshes;
            const std::string where = "replaced images, sequence " + std::to_string(seed) + ": ";
            Require(actual.loads == expected.loads, where + "a load differs");
            const auto differing = std::ranges::mismatch(actual.memory, expected.memory);
            Require(differing.in1 == actual.memory.end(), where + "memory differs at byte " + std::to_string(differing.in1 - actual.memory.begin()));
        }
        Require(std::getenv("APS5_NO_DCC_REFRESH_GPU_ORDERED") != nullptr || ordered != 0, "replaced images: no refresh of a surface with DCC kept the GPU's order");
        GuestAllocations::Mutation().Remove(Output.data());
        std::puts("replaced images tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
