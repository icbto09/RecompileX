#include "rx/Bridge.hpp"
#include "prx/libSceAvPlayer/include/HostCallbacks.hpp"

#include <sys/mman.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace {

constexpr std::uint64_t FunctionBytes = 16;
constexpr std::size_t GuestBytes = 16384;
constexpr int Functions = 9;

std::uint64_t guestBase = 0;
int calls[Functions] = {};
void* const object = reinterpret_cast<void*>(0x1234);

void Require(bool condition, const char* text) {
    if (!condition) throw std::runtime_error(text);
}

template <int Index>
void Entry(rx::GuestContext* context) {
    Require(context->gpr[rx::Rdi] == 0x1234, "a callback received another object");
    ++calls[Index];
    context->gpr[rx::Rax] = Index == 6 ? context->gpr[rx::Rdx] + context->gpr[rx::Rcx] : context->gpr[rx::Rsi] + context->gpr[rx::Rdx];
    context->gpr[rx::Rsp] += 8;
}

rx::GuestFunction Lookup(std::uint64_t address) {
    static constexpr rx::GuestFunction Entries[Functions] = {Entry<0>, Entry<1>, Entry<2>, Entry<3>, Entry<4>, Entry<5>, Entry<6>, Entry<7>, Entry<8>};
    const std::uint64_t offset = address - guestBase;
    return offset % FunctionBytes == 0 && offset / FunctionBytes < Functions ? Entries[offset / FunctionBytes] : nullptr;
}

template <typename T>
T Address(int function) {
    return reinterpret_cast<T>(guestBase + static_cast<std::uint64_t>(function) * FunctionBytes);
}

void Memory() {
    const auto memory = AvPlayer::HostCallbacks(AvPlayerMemAllocator{object, Address<AvPlayerAllocate>(0), Address<AvPlayerDeallocate>(1),
        Address<AvPlayerAllocateTexture>(2), Address<AvPlayerDeallocateTexture>(3)});
    Require(memory.allocate(memory.object_ptr, 16, 256) == reinterpret_cast<void*>(272), "allocate got other arguments");
    memory.deallocate(memory.object_ptr, nullptr);
    Require(memory.allocate_texture(memory.object_ptr, 64, 1024) == reinterpret_cast<void*>(1088), "allocate_texture got other arguments");
    memory.deallocate_texture(memory.object_ptr, nullptr);
}

void File() {
    const auto file = AvPlayer::HostCallbacks(AvPlayerFileReplacement{object, Address<AvPlayerOpenFile>(4), Address<AvPlayerCloseFile>(5),
        Address<AvPlayerReadOffsetFile>(6), Address<AvPlayerSizeFile>(7)});
    std::uint8_t buffer[4];
    file.open(file.object_ptr, "movie.mp4");
    file.close(file.object_ptr);
    Require(file.read_offset(file.object_ptr, buffer, 0x100000000, 4) == 4, "read_offset got other arguments");
    file.size(file.object_ptr);
}

void Event() {
    const auto event = AvPlayer::HostCallbacks(AvPlayerEventReplacement{object, Address<AvPlayerEventCallback>(8)});
    std::thread([&] { event.event_callback(event.object_ptr, 2, 0, nullptr); }).join();
}

void Missing() {
    const auto memory = AvPlayer::HostCallbacks(AvPlayerMemAllocator{});
    const auto event = AvPlayer::HostCallbacks(AvPlayerEventReplacement{});
    Require(memory.allocate == nullptr && memory.deallocate_texture == nullptr && event.event_callback == nullptr, "a missing callback became one");
}

}

int main() {
    void* guest = mmap(nullptr, GuestBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (guest == MAP_FAILED) return 2;
    guestBase = reinterpret_cast<std::uint64_t>(guest);
    rx::RegisterGuestModule(Lookup, &guestBase);
    try {
        Memory();
        File();
        Event();
        Missing();
        for (const int count : calls) Require(count == 1, "a stored callback did not run once");
    } catch (const std::exception& error) {
        std::printf("failed: %s\n", error.what());
        return 1;
    }
    std::puts("ok stored callbacks");
    return 0;
}
