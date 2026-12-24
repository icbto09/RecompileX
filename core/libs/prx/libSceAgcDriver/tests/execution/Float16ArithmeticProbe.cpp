#include "prx/libSceAgcDriver/Execution/include/Float16ArithmeticProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"

#include <spirv/unified1/spirv.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::array<std::uint32_t, 3> NativeCapabilities{spv::CapabilityFloat16, spv::CapabilityRoundingModeRTE, spv::CapabilityDenormPreserve};

void VerifyCandidates() {
    Require(AgcDriver::Float16PreserveNeedsProbe(VK_DRIVER_ID_MOLTENVK, VK_FALSE), "f16 arithmetic probe: MoltenVK is not probed");
    Require(!AgcDriver::Float16PreserveNeedsProbe(VK_DRIVER_ID_MOLTENVK, VK_TRUE), "f16 arithmetic probe: a device that declares the mode is probed");
    Require(!AgcDriver::Float16PreserveNeedsProbe(VK_DRIVER_ID_MESA_LLVMPIPE, VK_FALSE), "f16 arithmetic probe: another device without the mode is probed");
}

void VerifyLanes() {
    using AgcDriver::Float16LanesAgree;
    Require(Float16LanesAgree(0x3c008001u, 0x3c008001u), "f16 arithmetic probe: equal lanes differ");
    Require(Float16LanesAgree(0x7e01ff55u, 0xfe007c01u), "f16 arithmetic probe: two NaN results differ");
    Require(!Float16LanesAgree(0x00000001u, 0x00000000u) && !Float16LanesAgree(0x83ff0000u, 0x80000000u), "f16 arithmetic probe: a flushed denormal is accepted");
    Require(!Float16LanesAgree(0x00008000u, 0x00000000u), "f16 arithmetic probe: the sign of zero is ignored");
    Require(!Float16LanesAgree(0x00007e00u, 0x00007c00u) && !Float16LanesAgree(0x7c000000u, 0x7e000000u), "f16 arithmetic probe: NaN matches infinity");
    Require(!Float16LanesAgree(0x7e003c00u, 0x7e003c01u), "f16 arithmetic probe: a NaN lane hides the other lane");
}

int Test() {
    VerifyCandidates();
    VerifyLanes();
    const auto device = OpenVulkanTestDevice();
    if (device == nullptr) return 77;
    auto target = device->Target();
    std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
    const bool declared = std::ranges::all_of(NativeCapabilities, [&](const std::uint32_t capability) { return std::ranges::find(capabilities, capability) != capabilities.end(); });
    if (!declared) {
        if (!std::string_view(device->DeviceName()).starts_with("llvmpipe")) {
            std::cout << "f16 arithmetic probe skipped: " << device->DeviceName() << " declares no native f16 arithmetic\n";
            return 77;
        }
        capabilities.insert(capabilities.end(), NativeCapabilities.begin(), NativeCapabilities.end());
        target.supportedCapabilities = capabilities;
    }
    for (const bool widen : {false, true}) {
        target.float16DenormPreserve = widen;
        const auto probe = AgcDriver::ProbeFloat16Arithmetic(*device, target);
        Require(probe.compared != 0u, "f16 arithmetic probe: nothing was compared");
        std::string first;
        if (probe.first) first = ", first result " + std::to_string(probe.first->result) + ": " + std::to_string(probe.first->emulated) + " emulated, " + std::to_string(probe.first->native) + " native";
        Require(probe.mismatches == 0u, "f16 arithmetic probe: " + std::to_string(probe.mismatches) + " of " + std::to_string(probe.compared) + " results differ on " + std::string(device->DeviceName()) + first);
        std::cout << "f16 arithmetic probe: " << probe.compared << " results match on " << device->DeviceName() << (declared ? "" : ", which does not declare the mode") << (widen ? ", with native widening\n" : "\n");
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
