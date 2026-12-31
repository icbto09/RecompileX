#include "prx/libSceAgcDriver/Graphics/include/IndirectReadReport.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MeshInterfaceTrim.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MeshViewport.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::HasLooseMeshPosition;
using AgcDriver::Graphics::LooseMeshPositionsInverted;
using AgcDriver::Graphics::MirroredViewport;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> Module(std::initializer_list<std::vector<std::uint32_t>> instructions) {
    std::vector<std::uint32_t> words{spv::MagicNumber, 0x10400u, 0u, 64u, 0u};
    for (const auto& instruction : instructions) {
        words.push_back(static_cast<std::uint32_t>(instruction.size()) << 16u | instruction.front());
        words.insert(words.end(), instruction.begin() + 1, instruction.end());
    }
    return words;
}

const std::vector<std::uint32_t> Function{spv::OpFunction, 1u, 2u, 0u, 3u};

void Positions() {
    Require(HasLooseMeshPosition(Module({{spv::OpDecorate, 7u, spv::DecorationBuiltIn, spv::BuiltInPosition}, Function})), "a position variable decorated on its own was not found");
    Require(!HasLooseMeshPosition(Module({{spv::OpMemberDecorate, 7u, 0u, spv::DecorationBuiltIn, spv::BuiltInPosition}, Function})), "a position inside a per-vertex block was taken for a loose one");
    Require(!HasLooseMeshPosition(Module({{spv::OpDecorate, 7u, spv::DecorationBuiltIn, spv::BuiltInPointSize}, {spv::OpDecorate, 8u, spv::DecorationLocation, spv::BuiltInPosition}, Function})), "another output was taken for a position");
    Require(!HasLooseMeshPosition(Module({Function, {spv::OpDecorate, 7u, spv::DecorationBuiltIn, spv::BuiltInPosition}})), "words after the first function were read as decorations");
    for (const std::uint32_t broken : {0u, 9u << 16u | static_cast<std::uint32_t>(spv::OpDecorate)}) {
        auto module = Module({});
        module.push_back(broken);
        bool refused = false;
        try {
            static_cast<void>(HasLooseMeshPosition(module));
        } catch (const std::runtime_error&) {
            refused = true;
        }
        Require(refused, "a malformed module was accepted");
    }
}

void Drivers() {
    Require(LooseMeshPositionsInverted(VK_DRIVER_ID_MOLTENVK, nullptr) && LooseMeshPositionsInverted(VK_DRIVER_ID_MOLTENVK, ""), "MoltenVK does not have its loose mesh positions corrected");
    for (const auto driver : {VK_DRIVER_ID_MESA_LLVMPIPE, VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_DRIVER_ID_AMD_PROPRIETARY, VK_DRIVER_ID_MESA_RADV}) Require(!LooseMeshPositionsInverted(driver, nullptr), "a driver that orients mesh positions as Vulkan asks has its viewports mirrored");
    Require(!LooseMeshPositionsInverted(VK_DRIVER_ID_MOLTENVK, "0") && LooseMeshPositionsInverted(VK_DRIVER_ID_MESA_LLVMPIPE, "1"), "APS5_MESH_VIEWPORT_MIRROR does not override the driver's default");
}

float Row(const VkViewport& viewport, float y) {
    return viewport.y + viewport.height * (y + 1.0f) * 0.5f;
}

void Viewports() {
    constexpr std::array viewports{VkViewport{0, 1080, 1920, -1080, 0, 1}, VkViewport{0, 0, 1920, 1080, 0, 1}, VkViewport{16, 700, 320, -240, 0.25f, 0.75f}, VkViewport{-8, -32, 64, 128, 1, 0}, VkViewport{3, 5, 1, 1, 0, 1}};
    for (const auto& viewport : viewports) {
        const auto mirrored = MirroredViewport(viewport);
        Require(mirrored.x == viewport.x && mirrored.width == viewport.width && mirrored.minDepth == viewport.minDepth && mirrored.maxDepth == viewport.maxDepth, "mirroring changed more than the vertical axis");
        for (const float y : {-1.0f, -0.25f, 0.0f, 0.5f, 1.0f}) Require(std::abs(Row(mirrored, -y) - Row(viewport, y)) < 0.001f, "an inverted position does not land on the row the draw asked for");
        const auto restored = MirroredViewport(mirrored);
        Require(restored.y == viewport.y && restored.height == viewport.height, "mirroring twice does not restore the viewport");
    }
}

void Reports() {
    using namespace AgcDriver::Graphics;
    IndirectReadReport report;
    Require(report.Take().empty(), "a report without reads names a program");
    report.Describe(0x100, {"patched SGPR not folded", 0x24, 1, false, false, -1, {9, -1, false, false, false}, {10, -1, false, false, true}});
    Require(report.Take().empty(), "a program that was never read is reported");
    report.Read(0x100, 2.0);
    report.Read(0x100, 6.0);
    report.Read(0x200, 1.0);
    const auto text = report.Take();
    Require(text.find("0x100 x2 8.0 ms (longest 6.0) patched SGPR not folded, vertex, opcode 0x24, 1 records, draw index s-1, vertex s9/s-1, instance s10/s-1 read") == 0, "the costliest program is not described first: " + text);
    Require(text.find("0x200 x1 1.0 ms") != std::string::npos, "a program without a description is not reported: " + text);
    Require(report.Take().empty(), "a report repeats the reads of the previous one");
    for (std::uint64_t program = 1; program <= 2 * IndirectReadReport::MaxPrograms; ++program) report.Read(program << 16u, static_cast<double>(program));
    const auto many = report.Take();
    Require(many.size() < 4096 && many.find(std::to_string(IndirectReadReport::MaxPrograms - 2u - IndirectReadReport::ReportedPrograms) + " more programs") != std::string::npos, "the report is not bounded: " + many);
}

}

int main() {
    try {
        Positions();
        Drivers();
        Viewports();
        Reports();
        std::puts("mesh viewport tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
