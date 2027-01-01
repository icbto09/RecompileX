#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/Shutdown.hpp"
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
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::StorageTexture;

constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t RowTexels = 32;
constexpr std::size_t Unit = 65536;
constexpr std::size_t BlockBytes = 5 * Unit;
constexpr std::size_t ArgumentsOffset = 4 * Unit;

struct Surface {
    std::uint32_t width;
    std::uint32_t height;
};

constexpr Surface Large{256, 256};
constexpr Surface Small{128, 128};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreRowsCode{
    0x7e020211, 0x8f128510, 0x4a000012, 0x7e04020c, 0xf0201108, 0x00010200, 0xbf810000,
};

enum class Call { Direct, Indirect };

void Check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("queued image overwrite: " + what);
}

std::uint8_t* NewBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(block != nullptr, "cannot allocate the guest block");
#else
    auto* mapped = mmap(nullptr, BlockBytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Check(mapped != MAP_FAILED, "cannot allocate the guest block");
    auto* block = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapped) + Unit - 1) & ~(static_cast<std::uintptr_t>(Unit) - 1));
    if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
#endif
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

std::vector<std::uint32_t> Store(const std::uint8_t* block, const Surface& surface, std::uint32_t rows, std::uint32_t value, Call call) {
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    const auto code = reinterpret_cast<std::uintptr_t>(StoreRowsCode.data());
    std::array<std::uint32_t, 16> userData{};
    userData[4] = static_cast<std::uint32_t>(address >> 8u);
    userData[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((surface.width - 1u) & 3u) << 30u);
    userData[6] = ((surface.width - 1u) >> 2u) | ((surface.height - 1u) << 14u);
    userData[7] = 0xfacu | (TileR64KBX << 20u) | (Type2D << 28u);
    userData[12] = value;
    std::vector<std::uint32_t> words{
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, RowTexels, 1u, 1u,
        0xc0017600u, 0x213u, (16u << 1u) | (3u << 7u),
        0xc0007600u | (static_cast<std::uint32_t>(userData.size()) << 16u), 0x240u,
    };
    words.insert(words.end(), userData.begin(), userData.end());
    if (call == Call::Direct) {
        words.insert(words.end(), {0xc0031500u, surface.width / RowTexels, rows, 1u, 0x8041u});
        return words;
    }
    const auto arguments = address + ArgumentsOffset;
    words.insert(words.end(), {0xc0021102u, 1u, static_cast<std::uint32_t>(arguments), static_cast<std::uint32_t>(arguments >> 32u), 0xc0011602u, 0u, 0x8041u});
    return words;
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

void Append(std::vector<std::uint32_t>& words, std::vector<std::uint32_t> more) {
    words.insert(words.end(), more.begin(), more.end());
}

std::uint64_t Run(std::uint8_t* block, std::uint32_t rows, Call call, const std::string& what) {
    auto* arguments = reinterpret_cast<std::uint32_t*>(block + ArgumentsOffset);
    arguments[0] = Large.width / RowTexels;
    arguments[1] = rows;
    arguments[2] = 1u;
    std::uint64_t replaced = 0;
    for (std::uint32_t round = 1; round <= 4; ++round) {
        const auto small = 0x10000u * round + 1u;
        const auto large = 0x10000u * round + 2u;
        const auto before = StorageTexture::ReplacedImages();
        std::vector<std::uint32_t> words;
        Append(words, Store(block, Large, Large.height, 0u, Call::Direct));
        Append(words, Store(block, Small, Small.height, small, Call::Direct));
        Append(words, Store(block, Large, rows, large, call));
        Submit(words);
        AgcDriverWaitIdle_nid_postfix();
        replaced = StorageTexture::ReplacedImages() - before;
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(block), ArgumentsOffset);
        if (rows != Large.height && StorageTexture::AssumeStaleAliases()) {
            const auto texels = std::span(reinterpret_cast<const std::uint32_t*>(block), ArgumentsOffset / 4u);
            Check(std::ranges::all_of(texels, [&](std::uint32_t texel) { return texel == large || texel == 0u; }), what + ": memory holds texels of the small image in round " + std::to_string(round));
            Check(std::ranges::count(texels, large) == static_cast<std::ptrdiff_t>(texels.size() / 2u), what + ": memory does not hold the stored half in round " + std::to_string(round));
        }
        if (rows != Large.height) continue;
        const auto texels = std::span(reinterpret_cast<const std::uint32_t*>(block), ArgumentsOffset / 4u);
        Check(std::ranges::all_of(texels, [&](std::uint32_t texel) { return texel == large; }), what + ": memory does not hold the large image in round " + std::to_string(round));
    }
    return replaced;
}

}

int main(int argc, char** argv) {
    try {
        setenv("APS5_PIPELINED_DRAWS", "1", 1);
        setenv("APS5_PIPELINE_DISPATCH", "1", 1);
        setenv("APS5_PIPELINE_DISPATCH_MISSES", "1", 1);
        setenv("APS5_PROVEN_OVERWRITE", "1", 1);
        const std::string_view mode = argc > 1 ? argv[1] : "";
        const bool assumed = mode == "assumed";
        const bool off = mode == "off";
        if (off) setenv("APS5_NO_QUEUED_OVERWRITE", "1", 1);
        else unsetenv("APS5_NO_QUEUED_OVERWRITE");
        const bool aliases = mode == "aliases";
        if (aliases) setenv("APS5_ASSUME_STALE_ALIASES", "1", 1);
        else unsetenv("APS5_ASSUME_STALE_ALIASES");
        if (assumed) setenv("APS5_ASSUME_INDIRECT_OVERWRITE", "1", 1);
        else unsetenv("APS5_ASSUME_INDIRECT_OVERWRITE");
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
        }
        Shader shader{};
        shader.file_header = 0x34333231;
        shader.version = 0x18;
        shader.header_size = sizeof(Shader);
        shader.shader_size = sizeof(StoreRowsCode);
        shader.code = StoreRowsCode.data();
        AgcDriverRegisterShader_nid_postfix(&shader);
        auto* block = NewBlock();
        const auto whole = Run(block, Large.height, Call::Direct, "a whole store");
        Check((whole >= 2u) == !off, "the queued stores over whole images dropped " + std::to_string(whole) + " replaced images");
        const auto part = Run(block, Large.height / 2u, Call::Direct, "a store of half the rows");
        Check(off || (aliases ? part >= whole : part < whole), "a store of half the rows dropped as many images (" + std::to_string(part) + ") as a whole one");
        const auto indirect = Run(block, Large.height, Call::Indirect, "an indirect store");
        Check((indirect >= 2u) == (assumed || aliases), "an indirect store dropped " + std::to_string(indirect) + " replaced images");
        LibcRunShutdown_nid_postfix();
        std::puts("queued image overwrite tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
