#include "HalfMath.hpp"
#include "WaveGroups.hpp"

#include <vulkan/vulkan_core.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

struct Size {
    std::uint64_t width;
    std::uint64_t height;
    std::uint64_t depth;
};

struct Object {
    std::string kind;
    std::vector<std::uint32_t> words;
};

std::string output;
bool flushes = false;
bool compiles = true;
bool groups = false;
std::uint32_t width = 32;
const void* lookup = nullptr;
Object buffers[2];
Object* bound[2] = {};
Object other{"object", {}};
int releases = 0;

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Hex(std::uint64_t value) {
            char digits[32];
            std::snprintf(digits, sizeof(digits), " 0x%llx", static_cast<unsigned long long>(value));
            text += digits;
        }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };

    static void* Find(const char* name);
    static void* Lookup(void* library, const char* name);
    static void* Wrap(const char*, void* found) { return found; }
    static void Adjust(std::uint32_t type, void* structure) { stop_report::WaveGroups<Host>::Adjust(type, structure); }
    static bool RedirectLookup(const void* replacement) {
        lookup = replacement;
        return true;
    }
};

using Math = stop_report::HalfMath<Host>;

std::uint32_t Flush(std::uint32_t half) { return flushes && (half & 0x7c00) == 0 ? half & 0x8000 : half; }
bool Finite(std::uint32_t half) { return (half & 0x7c00) != 0x7c00; }
std::uint32_t Fused(std::uint32_t a, std::uint32_t b, std::uint32_t c) { return Finite(a) && Finite(b) && Finite(c) ? Flush(Math::Fused(Flush(a), Flush(b), Flush(c))) : 0x7e00; }

void Dispatch(std::uint64_t rows) {
    for (std::uint64_t row = 0; groups && row < rows; ++row) {
        const std::uint32_t thread = static_cast<std::uint32_t>(row % 64) ^ 5;
        const std::uint32_t values[4] = {thread / width, thread % width, width, 64 / width};
        std::memcpy(bound[1]->words.data() + row * 4, values, sizeof(values));
    }
    for (std::uint64_t row = 0; !groups && row < rows; ++row) {
        const std::uint32_t* const in = bound[0]->words.data() + row * 4;
        std::uint32_t* const out = bound[1]->words.data() + row * 8;
        std::memset(out, 0, 32);
        for (int lane = 0; lane < 2; ++lane) {
            const int shift = lane * 16;
            const std::uint32_t a = in[0] >> shift & 0xffff;
            const std::uint32_t b = in[1] >> shift & 0xffff;
            out[0] |= Fused(a, b, in[2] >> shift & 0xffff) << shift;
            out[1] |= Fused(0x3c00, a, b) << shift;
            out[2] |= Fused(a, b, 0x8000) << shift;
            out[4 + lane] = Math::Widen(a);
        }
        out[3] = Flush(Math::Narrow(in[3]));
    }
}

std::uintptr_t Message(void* target, void* selector, std::uintptr_t first, std::uintptr_t, std::uintptr_t third) {
    auto* const object = static_cast<Object*>(target);
    const std::string name = static_cast<const char*>(selector);
    if (name == "newLibraryWithSource:options:error:") return compiles ? reinterpret_cast<std::uintptr_t>(&other) : 0;
    if (name == "newBufferWithLength:options:") {
        static int next = 0;
        Object& buffer = buffers[next++ % 2];
        buffer.words.assign(first / 4, 0);
        return reinterpret_cast<std::uintptr_t>(&buffer);
    }
    if (name == "contents") return reinterpret_cast<std::uintptr_t>(object->words.data());
    if (name == "setBuffer:offset:atIndex:") bound[third] = reinterpret_cast<Object*>(first);
    if (name == "status") return 4;
    if (name == "release") ++releases;
    return reinterpret_cast<std::uintptr_t>(&other);
}

void DispatchMessage(void*, void*, Size groups, Size threads) { Dispatch(groups.width * threads.width); }

void* Pointer(const char* name) {
    static bool dispatching = false;
    dispatching = std::strcmp(name, "dispatchThreadgroups:threadsPerThreadgroup:") == 0;
    return dispatching ? nullptr : const_cast<char*>(name);
}

std::uintptr_t Send(void* target, void* selector, std::uintptr_t first, std::uintptr_t second, std::uintptr_t third, std::uintptr_t, Size groups, Size threads) {
    if (selector != nullptr) return Message(target, selector, first, second, third);
    DispatchMessage(target, selector, groups, threads);
    return 0;
}

void* FindClass(const char*) { return &other; }
void* CreateDevice() { return &other; }
void* Push() { return &other; }
void Pop(void*) {}

void* Host::Find(const char* name) {
    const std::map<std::string, void*> found{{"objc_msgSend", reinterpret_cast<void*>(Send)}, {"sel_registerName", reinterpret_cast<void*>(Pointer)}, {"objc_getClass", reinterpret_cast<void*>(FindClass)},
        {"MTLCreateSystemDefaultDevice", reinterpret_cast<void*>(CreateDevice)}, {"objc_autoreleasePoolPush", reinterpret_cast<void*>(Push)}, {"objc_autoreleasePoolPop", reinterpret_cast<void*>(Pop)}};
    const auto at = found.find(name);
    return at == found.end() ? nullptr : at->second;
}

void GetProperties(void*, VkPhysicalDeviceProperties2* chain) {
    for (auto* at = reinterpret_cast<VkBaseOutStructure*>(chain); at != nullptr; at = at->pNext) {
        if (at->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES) {
            auto* const sizes = reinterpret_cast<VkPhysicalDeviceSubgroupSizeControlProperties*>(at);
            sizes->minSubgroupSize = 4;
            sizes->maxSubgroupSize = 32;
            sizes->maxComputeWorkgroupSubgroups = 256;
        }
        if (at->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES) continue;
        auto* const controls = reinterpret_cast<VkPhysicalDeviceFloatControlsProperties*>(at);
        controls->denormBehaviorIndependence = VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE;
        controls->roundingModeIndependence = VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE;
        controls->shaderRoundingModeRTEFloat16 = VK_TRUE;
    }
}

void* InstanceLookup(void*, const char* name) { return std::strcmp(name, "vkGetPhysicalDeviceProperties2") == 0 ? reinterpret_cast<void*>(GetProperties) : nullptr; }
void* Host::Lookup(void*, const char* name) { return std::strcmp(name, "vkGetInstanceProcAddr") == 0 ? reinterpret_cast<void*>(InstanceLookup) : std::strcmp(name, "other") == 0 ? static_cast<void*>(&other) : nullptr; }

double Value(std::uint32_t half) {
    const std::uint32_t exponent = half >> 10 & 31;
    const double size = std::ldexp((half & 0x3ff) + (exponent != 0 ? 1024 : 0), static_cast<int>(exponent != 0 ? exponent : 1) - 25);
    return (half & 0x8000) != 0 ? -size : size;
}

bool Nearest(__float128 exact, std::uint32_t half) {
    const __float128 size = exact < 0 ? -exact : exact;
    const std::uint32_t magnitude = half & 0x7fff;
    if (exact != 0 && (exact < 0) != ((half & 0x8000) != 0)) return false;
    if (magnitude == 0x7c00) return size >= 65520;
    const __float128 own = Value(magnitude);
    const __float128 above = magnitude == 0x7bff ? 65536 : Value(magnitude + 1);
    const __float128 below = magnitude == 0 ? own : Value(magnitude - 1);
    const __float128 distance = size > own ? size - own : own - size;
    const __float128 up = above - size;
    const __float128 down = size - below;
    const bool even = (magnitude & 1) == 0;
    return (distance < up || (distance == up && even)) && (magnitude == 0 || distance < down || (distance == down && even));
}

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

bool Arithmetic() {
    std::uint64_t state = 1;
    const auto random = [&] {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 40);
    };
    for (int round = 0; round < 3000000; ++round) {
        const std::uint32_t bits = random();
        std::uint32_t a = random() & 0xffff;
        std::uint32_t b = random() & 0xffff;
        std::uint32_t c = random() & 0xffff;
        if ((bits & 3) == 1) a &= 0x83ff;
        if ((bits & 12) == 4) c &= 0x87ff;
        if ((bits & 48) == 16) b = (b & 0x83ff) | 0x3800;
        if (!Finite(a) || !Finite(b) || !Finite(c)) continue;
        const __float128 exact = static_cast<__float128>(Value(a)) * Value(b) + Value(c);
        if (!Nearest(exact, Math::Fused(a, b, c))) return std::printf("0x%x 0x%x 0x%x gives 0x%x\n", a, b, c, Math::Fused(a, b, c)), false;
    }
    for (std::uint32_t half = 0; half < 0x10000; ++half) {
        float wide;
        const std::uint32_t bits = Math::Widen(half);
        std::memcpy(&wide, &bits, sizeof(wide));
        if (Finite(half) && (static_cast<double>(wide) != Value(half) || std::signbit(wide) != ((half & 0x8000) != 0))) return false;
    }
    for (int round = 0; round < 3000000; ++round) {
        const std::uint32_t bits = (random() & 0x807fffff) | (90 + random() % 60) << 23 | (random() & 1) << 31;
        float single;
        std::memcpy(&single, &bits, sizeof(single));
        if (!Nearest(single, Math::Narrow(bits))) return std::printf("0x%x gives 0x%x\n", bits, Math::Narrow(bits)), false;
    }
    return Math::Fused(0x8000, 0x3c00, 0x8000) == 0x8000 && Math::Fused(0x3c00, 0x3c00, 0xbc00) == 0 && Math::Fused(0x8000, 0x3c00, 0) == 0;
}

}

int main() {
    bool passed = Expect("half arithmetic", Arithmetic());
    flushes = true;
    passed = Expect("flushed denormals found", !Math::Offer() && lookup == nullptr && output.find(" that differ 0") == std::string::npos && output.find(" half math not offered to the driver\n") != std::string::npos) && passed;
    flushes = false;
    compiles = false;
    output.clear();
    passed = Expect("nothing measured", !Math::Offer() && lookup == nullptr && output.find(" kernel error \n half math results 0 that differ 0\n") == 0) && passed;
    compiles = true;
    output.clear();
    releases = 0;
    passed = Expect("exact math offered", Math::Offer() && lookup != nullptr && output.find(" that differ 0\n half math offered to the driver\n") != std::string::npos && releases == 7) && passed;
    const auto find = reinterpret_cast<void* (*)(void*, const char*)>(reinterpret_cast<std::uintptr_t>(lookup));
    const auto instance = reinterpret_cast<PFN_vkGetInstanceProcAddr>(find(nullptr, "vkGetInstanceProcAddr"));
    VkPhysicalDeviceFloatControlsProperties controls{};
    controls.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
    VkPhysicalDeviceDriverProperties driver{};
    driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    driver.pNext = &controls;
    VkPhysicalDeviceProperties2 chain{};
    chain.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    chain.pNext = &driver;
    reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(instance(nullptr, "vkGetPhysicalDeviceProperties2"))(nullptr, &chain);
    passed = Expect("driver told", controls.shaderDenormPreserveFloat16 == VK_TRUE && controls.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL && controls.shaderRoundingModeRTEFloat16 == VK_TRUE &&
        controls.shaderDenormPreserveFloat32 == VK_FALSE && controls.shaderDenormFlushToZeroFloat16 == VK_FALSE && controls.roundingModeIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE && controls.pNext == nullptr) && passed;
    VkPhysicalDeviceSubgroupSizeControlProperties sizes{};
    sizes.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES;
    const auto told = [&](std::uint32_t threads) {
        groups = true;
        width = threads;
        output.clear();
        const bool offered = stop_report::WaveGroups<Host>::Offer();
        groups = false;
        sizes.minSubgroupSize = sizes.requiredSubgroupSizeStages = 0;
        chain.pNext = &sizes;
        reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(instance(nullptr, "vkGetPhysicalDeviceProperties2"))(nullptr, &chain);
        return offered;
    };
    passed = Expect("other widths refused", !told(16) && sizes.minSubgroupSize == 4 && sizes.requiredSubgroupSizeStages == 0 && output == " threads in groups of 32 16384 wrong 16384 wide waves not offered to the driver\n") && passed;
    passed = Expect("wide waves offered", told(32) && sizes.minSubgroupSize == 32 && sizes.maxSubgroupSize == 32 && sizes.maxComputeWorkgroupSubgroups == 256 && sizes.requiredSubgroupSizeStages == VK_SHADER_STAGE_COMPUTE_BIT &&
        output == " threads in groups of 32 16384 wrong 0 wide waves offered to the driver\n") && passed;
    passed = Expect("other functions unchanged", find(nullptr, "other") == &other && find(nullptr, "none") == nullptr && instance(nullptr, "vkCreateDevice") == nullptr) && passed;
    std::puts(passed ? "ok half math" : "failed half math");
    return passed ? 0 : 1;
}
