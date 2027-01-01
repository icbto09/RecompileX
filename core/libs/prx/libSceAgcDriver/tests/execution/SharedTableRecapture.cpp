#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Textures = 300;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t TextureBytes = 256;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t VertexOffset = 256;
constexpr std::size_t PixelOffset = 512;
constexpr std::size_t OutputOffset = 4096;
constexpr std::size_t OutputBytes = 16384;
constexpr std::size_t HeapOffset = 65536;
constexpr std::size_t TexturesOffset = HeapOffset + 65536;
constexpr std::size_t SrtOffset = TexturesOffset + 65536;
constexpr std::size_t Slots = 64;
constexpr std::size_t BlockBytes = SrtOffset + 65536;
constexpr std::array<std::uint32_t, 13> TriangleVertexCode{0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u, 0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u};
constexpr std::array<std::uint32_t, 20> TablePixelCode{0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xd7650002u, 0x000100c1u, 0x7e200502u, 0x9310b010u, 0xbf8cc07fu, 0xf42c0502u, 0x20000000u, 0x7e000280u, 0x7e020280u, 0xbf8cc07fu, 0xf09c0f08u, 0x00450000u, 0xbf8c3f70u, 0xf800180fu, 0x03020100u, 0xbf810000u};

class GuestBlock {
public:
    GuestBlock() {
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) {
#ifdef _WIN32
            GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
            GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04, BlockBytes);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
#endif
        }
        Require(block != nullptr, "shared table recapture: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t At(std::size_t offset) const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + offset)); }
    std::uint8_t* Bytes(std::size_t offset) const { return block + offset; }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 4> V(std::uint64_t address, std::uint32_t stride, std::uint32_t records) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), records, stride == 0u ? 0x31016facu : 0x01016facu};
}

std::vector<std::uint32_t> Pm4(std::uint32_t opcode, std::initializer_list<std::uint32_t> body) {
    std::vector<std::uint32_t> words{0xc0000000u | (static_cast<std::uint32_t>(body.size() - 1) << 16u) | (opcode << 8u)};
    words.insert(words.end(), body);
    return words;
}

void WriteRecord(const GuestBlock& block, std::uint32_t record, std::uint32_t texture) {
    const auto address = block.At(TexturesOffset + std::size_t{texture} * TextureBytes);
    const std::array<std::uint32_t, 8> words{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u), 0u, 0xfacu | (Type2D << 28u), 0u, 0u, 0u, 0u};
    std::memcpy(block.Bytes(HeapOffset + std::size_t{record} * Stride), words.data(), sizeof(words));
}

void Prepare(const GuestBlock& block) {
    std::memcpy(block.Bytes(VertexOffset), TriangleVertexCode.data(), sizeof(TriangleVertexCode));
    std::memcpy(block.Bytes(PixelOffset), TablePixelCode.data(), sizeof(TablePixelCode));
    std::memset(block.Bytes(TexturesOffset), 0x40, std::size_t{TextureBytes});
    std::memset(block.Bytes(TexturesOffset + TextureBytes), 0xff, std::size_t{TextureBytes});
    for (std::uint32_t record = 0; record < Textures; ++record) WriteRecord(block, record, 0);
    for (std::size_t slot = 0; slot < Slots; ++slot) {
        const auto heap = V(block.At(HeapOffset), Stride, Textures);
        std::memcpy(block.Bytes(SrtOffset + slot * 64), heap.data(), sizeof(heap));
    }
}

void SubmitDraw(const GuestBlock& block, std::size_t key) {
    std::vector<std::uint32_t> words;
    const auto color = block.At(OutputOffset);
    const auto vertex = block.At(VertexOffset);
    const auto pixel = block.At(PixelOffset);
    const auto srt = block.At(SrtOffset + key % Slots * 64);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000}, {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800}, {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa}, {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240}, {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028}, {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u}, {0x3b8, 0x9000000}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040}, {0x81, 0x80000000}, {0x82, 0x40040}, {0x90, 0x80000000}, {0x91, 0x40040}, {0x94, 0x80000000}, {0x95, 0x40040},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)}, {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}, {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}, {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 0}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 2u << 1u},
        {0x00c, static_cast<std::uint32_t>(srt)}, {0x00d, static_cast<std::uint32_t>(srt >> 32u)},
    };
    const auto append = [&](const std::vector<std::uint32_t>& packet) { words.insert(words.end(), packet.begin(), packet.end()); };
    append(Pm4(0x79, {0x242, 4}));
    for (const auto& [offset, value] : context) append(Pm4(0x69, {offset, value}));
    for (const auto& [offset, value] : shader) append(Pm4(0x76, {offset, value}));
    append(Pm4(0x2d, {3, 2}));
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "shared table recapture: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

unsigned Brightest(const GuestBlock& block) {
    AgcDriver::GuestMemory::FlushGpuWrites(block.At(OutputOffset), OutputBytes);
    const auto* bytes = block.Bytes(OutputOffset);
    return *std::max_element(bytes, bytes + OutputBytes);
}

const GuestBlock* Changed = nullptr;
std::atomic<bool> ChangeArmed{false};

void ChangeTableBeforeCheck() {
    if (!ChangeArmed.exchange(false)) return;
    for (std::uint32_t record = 0; record < Textures; ++record) WriteRecord(*Changed, record, 1);
}

void Run(const GuestBlock& block) {
    using AgcDriver::DriverDetail::captureChangeRetries;
    std::size_t key = 0;
    for (int warm = 0; warm < 4; ++warm) SubmitDraw(block, key++);
    const auto before = Brightest(block);
    const auto supplied = AgcDriver::ShaderMemory::Supplies().shared;
    const auto vouched = AgcDriver::ShaderMemory::Vouches().blocks;
    const auto retries = captureChangeRetries.load();
    SubmitDraw(block, key++);
    Require(Brightest(block) == before && before != 0u && before != 255u, "shared table recapture: the first texture was not drawn");
    Require(captureChangeRetries.load() == retries, "shared table recapture: a draw whose table did not change was prepared again");
    Require(AgcDriver::ShaderMemory::Supplies().shared - supplied >= Textures * 8u, "shared table recapture: the table was not read by reference");
#ifndef _WIN32
    Require(AgcDriver::ShaderMemory::Vouches().blocks > vouched, "shared table recapture: the unchanged table was compared word by word");
#endif
    Changed = &block;
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(&ChangeTableBeforeCheck);
    ChangeArmed.store(true);
    SubmitDraw(block, key++);
    AgcDriver::DriverDetail::Driver::SetCaptureCheckHook(nullptr);
    Require(!ChangeArmed.load(), "shared table recapture: the check seam did not run");
    const auto after = Brightest(block);
    std::printf("shared table recapture: brightest byte %u, then %u once every record changed after the capture; %llu draw(s) prepared again\n", before, after, static_cast<unsigned long long>(captureChangeRetries.load() - retries));
    Require(captureChangeRetries.load() == retries + 1u, "shared table recapture: the draw was not prepared again exactly once");
    Require(after == 255u, "shared table recapture: the draw used the table it captured before the change");
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_NO_DRAW_SRT_ENTRIES", "1");
#else
    setenv("APS5_NO_DRAW_SRT_ENTRIES", "1", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        const GuestBlock block;
        Prepare(block);
        Run(block);
        AgcDriverShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Shared table recapture tests passed\n";
    return 0;
}
