#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::Graphics {

namespace {

constexpr std::size_t DrainObjects = 512;
constexpr auto DrainAge = std::chrono::milliseconds(100);
constexpr auto ReportInterval = std::chrono::seconds(10);

struct Counters {
    std::size_t atOnce = 0;
    std::size_t atIdle = 0;
    std::size_t waits = 0;
    std::chrono::steady_clock::duration waited{};
    std::chrono::steady_clock::time_point reported{};
};

struct Deferred {
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr;
    PFN_vkAllocateMemory allocateMemory = nullptr;
    PFN_vkBindBufferMemory bindBufferMemory = nullptr;
    PFN_vkBindBufferMemory2 bindBufferMemory2 = nullptr;
    std::vector<VkBuffer> buffers;
    std::vector<VkDeviceMemory> memory;
    std::unordered_set<VkBuffer> plainBuffers;
    std::unordered_set<VkDeviceMemory> plainMemory;
    std::chrono::steady_clock::time_point oldest{};
    Counters counters;
};

struct Registry {
    std::mutex mutex;
    std::unordered_map<VkDevice, Deferred> devices;
    std::unordered_map<VkDevice, PFN_vkGetDeviceProcAddr> resolvers;
    PFN_vkGetDeviceProcAddr latest = nullptr;
};

Registry& registry() {
    static auto& state = *new Registry();
    return state;
}

PFN_vkGetDeviceProcAddr resolverFor(VkDevice device) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.resolvers.find(device);
    return found == state.resolvers.end() ? state.latest : found->second;
}

void destroyAll(VkDevice device, const Deferred& deferred) noexcept {
    for (const auto buffer : deferred.buffers) deferred.destroyBuffer(device, buffer, nullptr);
    for (const auto memory : deferred.memory) MemoryAccounting::Free(deferred.freeMemory, device, memory);
}

template<typename THandle>
bool defer(VkDevice device, THandle handle, std::vector<THandle> Deferred::*list, std::unordered_set<THandle> Deferred::*plain) noexcept {
    try {
        auto& state = registry();
        std::lock_guard lock(state.mutex);
        const auto found = state.devices.find(device);
        if (found == state.devices.end()) return false;
        auto& deferred = found->second;
        if ((deferred.*plain).erase(handle) != 0) {
            ++deferred.counters.atOnce;
            return false;
        }
        if (deferred.buffers.empty() && deferred.memory.empty()) deferred.oldest = std::chrono::steady_clock::now();
        (deferred.*list).push_back(handle);
        return true;
    } catch (...) {
        return false;
    }
}

VKAPI_ATTR void VKAPI_CALL deferredDestroyBuffer(VkDevice device, VkBuffer buffer, const VkAllocationCallbacks* allocator) {
    if (buffer == VK_NULL_HANDLE || defer(device, buffer, &Deferred::buffers, &Deferred::plainBuffers)) return;
    reinterpret_cast<PFN_vkDestroyBuffer>(resolverFor(device)(device, "vkDestroyBuffer"))(device, buffer, allocator);
}

VKAPI_ATTR void VKAPI_CALL deferredFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
    if (memory == VK_NULL_HANDLE || defer(device, memory, &Deferred::memory, &Deferred::plainMemory)) return;
    MemoryAccounting::Free(reinterpret_cast<PFN_vkFreeMemory>(resolverFor(device)(device, "vkFreeMemory")), device, memory, allocator);
}

template<typename TFunction>
TFunction original(VkDevice device, const char* name, TFunction Deferred::*function) {
    {
        auto& state = registry();
        std::lock_guard lock(state.mutex);
        if (const auto found = state.devices.find(device); found != state.devices.end()) return found->second.*function;
    }
    return reinterpret_cast<TFunction>(resolverFor(device)(device, name));
}

template<typename THandle>
void noteCreated(VkDevice device, THandle handle, std::unordered_set<THandle> Deferred::*plain, bool isPlain) noexcept {
    try {
        auto& state = registry();
        std::lock_guard lock(state.mutex);
        const auto found = state.devices.find(device);
        if (found == state.devices.end()) return;
        if (isPlain) (found->second.*plain).insert(handle);
        else (found->second.*plain).erase(handle);
    } catch (...) {
    }
}

void noteBound(VkDevice device, VkBuffer buffer, VkDeviceMemory memory) noexcept {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.devices.find(device);
    if (found != state.devices.end() && !found->second.plainBuffers.contains(buffer)) found->second.plainMemory.erase(memory);
}

bool addressable(const VkBufferCreateInfo& info) {
    if ((info.usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0) return true;
    for (const auto* next = static_cast<const VkBaseInStructure*>(info.pNext); next != nullptr; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR) return true;
    }
    return false;
}

VKAPI_ATTR VkResult VKAPI_CALL notingCreateBuffer(VkDevice device, const VkBufferCreateInfo* info, const VkAllocationCallbacks* allocator, VkBuffer* buffer) {
    const auto result = original(device, "vkCreateBuffer", &Deferred::createBuffer)(device, info, allocator, buffer);
    if (result == VK_SUCCESS) noteCreated(device, *buffer, &Deferred::plainBuffers, !addressable(*info));
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL notingAllocateMemory(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* allocator, VkDeviceMemory* memory) {
    const auto result = original(device, "vkAllocateMemory", &Deferred::allocateMemory)(device, info, allocator, memory);
    if (result == VK_SUCCESS) noteCreated(device, *memory, &Deferred::plainMemory, true);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL notingBindBufferMemory(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset) {
    noteBound(device, buffer, memory);
    return original(device, "vkBindBufferMemory", &Deferred::bindBufferMemory)(device, buffer, memory, offset);
}

VKAPI_ATTR VkResult VKAPI_CALL notingBindBufferMemory2(VkDevice device, std::uint32_t count, const VkBindBufferMemoryInfo* infos) {
    for (std::uint32_t index = 0; index < count; ++index) noteBound(device, infos[index].buffer, infos[index].memory);
    return original(device, "vkBindBufferMemory2", &Deferred::bindBufferMemory2)(device, count, infos);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL deferringDeviceProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkDestroyBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&deferredDestroyBuffer);
    if (std::strcmp(name, "vkFreeMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&deferredFreeMemory);
    const auto function = resolverFor(device)(device, name);
    if (function == nullptr) return nullptr;
    if (std::strcmp(name, "vkCreateBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&notingCreateBuffer);
    if (std::strcmp(name, "vkAllocateMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&notingAllocateMemory);
    if (std::strcmp(name, "vkBindBufferMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&notingBindBufferMemory);
    if (std::strcmp(name, "vkBindBufferMemory2") == 0 || std::strcmp(name, "vkBindBufferMemory2KHR") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&notingBindBufferMemory2);
    return function;
}

void report(Counters& counters) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - counters.reported < ReportInterval) return;
    AgcDriver::ProfilePrint_nid_no_patch("[destroy] (10 s) %zu buffers and allocations destroyed at once, %zu after %zu waits for an idle queue, %.1f ms in total\n", counters.atOnce, counters.atIdle, counters.waits, std::chrono::duration<double, std::milli>(counters.waited).count());
    counters = {};
    counters.reported = now;
}

}

PFN_vkGetDeviceProcAddr DeferDestructionToIdle(VkDevice device, PFN_vkGetDeviceProcAddr resolver) {
    if (device == VK_NULL_HANDLE || resolver == nullptr) throw std::invalid_argument("AGC graphics: deferred destruction needs a device and its resolver");
    Deferred deferred;
    deferred.destroyBuffer = reinterpret_cast<PFN_vkDestroyBuffer>(resolver(device, "vkDestroyBuffer"));
    deferred.freeMemory = reinterpret_cast<PFN_vkFreeMemory>(resolver(device, "vkFreeMemory"));
    deferred.createBuffer = reinterpret_cast<PFN_vkCreateBuffer>(resolver(device, "vkCreateBuffer"));
    deferred.allocateMemory = reinterpret_cast<PFN_vkAllocateMemory>(resolver(device, "vkAllocateMemory"));
    deferred.bindBufferMemory = reinterpret_cast<PFN_vkBindBufferMemory>(resolver(device, "vkBindBufferMemory"));
    deferred.bindBufferMemory2 = reinterpret_cast<PFN_vkBindBufferMemory2>(resolver(device, "vkBindBufferMemory2"));
    if (deferred.bindBufferMemory2 == nullptr) deferred.bindBufferMemory2 = reinterpret_cast<PFN_vkBindBufferMemory2>(resolver(device, "vkBindBufferMemory2KHR"));
    deferred.counters.reported = std::chrono::steady_clock::now();
    if (deferred.destroyBuffer == nullptr || deferred.freeMemory == nullptr) throw std::runtime_error("AGC graphics: missing Vulkan function: vkDestroyBuffer or vkFreeMemory");
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!state.devices.empty() && state.latest != resolver) throw std::runtime_error("AGC graphics: deferred destruction found two different device resolvers");
    if (!state.devices.emplace(device, std::move(deferred)).second) throw std::runtime_error("AGC graphics: deferred destruction was set up twice for one device");
    state.resolvers.insert_or_assign(device, resolver);
    state.latest = resolver;
    return &deferringDeviceProc;
}

void DestroyDeferredAtIdle(const Context& context, std::chrono::steady_clock::time_point now) {
    auto& state = registry();
    {
        std::lock_guard lock(state.mutex);
        const auto found = state.devices.find(context.device);
        if (found == state.devices.end()) return;
        report(found->second.counters);
        const auto objects = found->second.buffers.size() + found->second.memory.size();
        if (objects == 0 || (objects < DrainObjects && now - found->second.oldest < DrainAge)) return;
    }
    const auto started = std::chrono::steady_clock::now();
    const auto idle = context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue);
    const auto waited = std::chrono::steady_clock::now() - started;
    if (idle != VK_SUCCESS && idle != VK_ERROR_DEVICE_LOST) throw std::runtime_error("AGC graphics: vkQueueWaitIdle before destroying deferred objects: Vulkan result " + std::to_string(idle));
    Deferred taken;
    {
        std::lock_guard lock(state.mutex);
        const auto found = state.devices.find(context.device);
        if (found == state.devices.end()) return;
        taken.destroyBuffer = found->second.destroyBuffer;
        taken.freeMemory = found->second.freeMemory;
        taken.buffers.swap(found->second.buffers);
        taken.memory.swap(found->second.memory);
        auto& counters = found->second.counters;
        counters.atIdle += taken.buffers.size() + taken.memory.size();
        ++counters.waits;
        counters.waited += waited;
    }
    destroyAll(context.device, taken);
}

void DestroyDeferredObjects(VkDevice device) noexcept {
    Deferred taken;
    {
        auto& state = registry();
        std::lock_guard lock(state.mutex);
        const auto found = state.devices.find(device);
        if (found == state.devices.end()) return;
        taken = std::move(found->second);
        state.devices.erase(found);
    }
    destroyAll(device, taken);
}

bool IsDeferredMemoryFree(PFN_vkFreeMemory freeMemory) {
    return freeMemory == &deferredFreeMemory;
}

std::size_t DeferredObjects(VkDevice device) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.devices.find(device);
    return found == state.devices.end() ? 0 : found->second.buffers.size() + found->second.memory.size();
}

}
