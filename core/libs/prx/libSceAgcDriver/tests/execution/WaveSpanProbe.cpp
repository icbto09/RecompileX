#include "prx/libSceAgcDriver/Execution/include/WaveSpanProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"

#include <exception>
#include <iostream>
#include <string>
#include <string_view>

namespace {

using AgcDriver::Graphics::Require;

void VerifyCandidates() {
    using AgcDriver::WaveSpanNeedsProbe;
    Require(WaveSpanNeedsProbe(VK_DRIVER_ID_MOLTENVK, 32u, 32u, 0u), "wave span probe: an Apple GPU behind MoltenVK is not probed");
    Require(!WaveSpanNeedsProbe(VK_DRIVER_ID_MOLTENVK, 32u, 32u, VK_SHADER_STAGE_COMPUTE_BIT), "wave span probe: a device that sets the subgroup size is probed");
    Require(!WaveSpanNeedsProbe(VK_DRIVER_ID_MOLTENVK, 4u, 4u, 0u) && !WaveSpanNeedsProbe(VK_DRIVER_ID_MOLTENVK, 32u, 64u, 0u), "wave span probe: a device without 32-wide subgroups is probed");
    Require(!WaveSpanNeedsProbe(VK_DRIVER_ID_MESA_LLVMPIPE, 32u, 32u, 0u), "wave span probe: another driver is probed");
}

int Test() {
    VerifyCandidates();
    const auto device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    auto target = device->Target();
    const auto width = target.subgroupSize;
    if (width > 32u) {
        std::cout << "wave span probe skipped: subgroups of " << width << " lanes\n";
        return VulkanTestSkipped;
    }
    target.subgroupSize = 32u;
    target.spannedWaves = true;
    for (const bool anyWidth : {true, false}) {
        target.spannedAnySubgroup = anyWidth;
        const auto probe = AgcDriver::ProbeWaveSpan(*device, target);
        const std::string name = std::string(anyWidth ? "any width" : "32 lanes") + " on subgroups of " + std::to_string(width) + " lanes";
        Require(probe.compared != 0u, "wave span probe: nothing was compared for " + name);
        const bool fits = anyWidth || (width == 32u && device->ComputeFullSubgroups());
        Require((probe.mismatches == 0u) == fits, "wave span probe: " + std::to_string(probe.mismatches) + " of " + std::to_string(probe.compared) + " results differ for " + name + ", first in lane " + std::to_string(probe.lane) + " word " + std::to_string(probe.word));
        std::cout << "wave span probe: " << probe.mismatches << " of " << probe.compared << " results differ for " << name << "\n";
    }
    return 0;
}

}

int main() {
    try {
        return Test();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
