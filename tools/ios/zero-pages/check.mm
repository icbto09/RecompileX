#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr std::size_t Bytes = std::size_t{64} << 20u;
constexpr std::size_t Quarter = Bytes / 4;

enum class Way { ReusableElsewhere, FreeElsewhere, ReusableInPlace, FreshMemory };

double megabytes(std::uint64_t bytes) {
    return static_cast<double>(bytes) / 1048576.0;
}

double footprint() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count);
    return megabytes(info.phys_footprint);
}

mach_port_t memoryEntry(std::size_t bytes) {
    memory_object_size_t size = bytes;
    mach_port_t entry = MACH_PORT_NULL;
    const auto result = mach_make_memory_entry_64(mach_task_self(), &size, 0, MAP_MEM_NAMED_CREATE | VM_PROT_ALL, &entry, MACH_PORT_NULL);
    if (result != KERN_SUCCESS) std::printf("  memory entry failed: %s\n", mach_error_string(result));
    return entry;
}

bool mapEntry(mach_port_t entry, std::uint8_t* at, std::size_t bytes, int protection) {
    auto target = reinterpret_cast<mach_vm_address_t>(at);
    return mach_vm_map(mach_task_self(), &target, bytes, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, entry, 0, FALSE, protection, VM_PROT_ALL, VM_INHERIT_SHARE) == KERN_SUCCESS;
}

const char* releaseElsewhere(std::uint8_t* memory, int advice) {
    mach_vm_address_t second = 0;
    vm_prot_t current = VM_PROT_NONE;
    vm_prot_t most = VM_PROT_NONE;
    if (mach_vm_remap(mach_task_self(), &second, Bytes, 0, VM_FLAGS_ANYWHERE, mach_task_self(), reinterpret_cast<mach_vm_address_t>(memory), FALSE, &current, &most, VM_INHERIT_NONE) != KERN_SUCCESS) return "the second mapping failed";
    const char* outcome = "done";
    if (mach_vm_protect(mach_task_self(), second, Bytes, FALSE, VM_PROT_READ | VM_PROT_WRITE) != KERN_SUCCESS) outcome = "the second mapping cannot be written";
    else if (madvise(reinterpret_cast<void*>(second), Bytes, advice) != 0) outcome = std::strerror(errno);
    mach_vm_deallocate(mach_task_self(), second, Bytes);
    return outcome;
}

const char* release(Way way, std::uint8_t* memory, mach_port_t& entry) {
    if (way == Way::ReusableElsewhere) return releaseElsewhere(memory, MADV_FREE_REUSABLE);
    if (way == Way::FreeElsewhere) return releaseElsewhere(memory, MADV_FREE);
    if (way == Way::ReusableInPlace) return madvise(memory, Bytes, MADV_FREE_REUSABLE) == 0 ? "done" : std::strerror(errno);
    const auto fresh = memoryEntry(Bytes);
    if (fresh == MACH_PORT_NULL || !mapEntry(fresh, memory, Bytes, PROT_READ)) return "mapping fresh memory failed";
    mach_port_deallocate(mach_task_self(), entry);
    entry = fresh;
    return "done";
}

std::size_t residentPages(std::uint8_t* memory) {
    const auto page = static_cast<std::size_t>(getpagesize());
    std::vector<char> states(Bytes / page);
    if (mincore(memory, Bytes, states.data()) != 0) return 0;
    return static_cast<std::size_t>(std::count_if(states.begin(), states.end(), [](char state) { return (state & MINCORE_INCORE) != 0; }));
}

bool holds(const std::uint8_t* memory, std::size_t begin, std::size_t end, std::uint8_t value) {
    return std::all_of(memory + begin, memory + end, [value](std::uint8_t byte) { return byte == value; });
}

bool fillOnGpu(id<MTLDevice> device, std::uint8_t* memory, std::size_t begin, std::uint8_t value) {
    id<MTLBuffer> buffer = [device newBufferWithBytesNoCopy:memory length:Bytes options:MTLResourceStorageModeShared deallocator:nil];
    if (buffer == nil) return false;
    id<MTLCommandBuffer> commands = [[device newCommandQueue] commandBuffer];
    id<MTLBlitCommandEncoder> encoder = [commands blitCommandEncoder];
    [encoder fillBuffer:buffer range:NSMakeRange(begin, Quarter) value:value];
    [encoder endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    std::printf("  with a Metal buffer over it   %7.1f MB\n", footprint());
    return commands.status == MTLCommandBufferStatusCompleted;
}

void check(Way way, const char* name, id<MTLDevice> device) {
    @autoreleasepool {
        std::printf("%s\n", name);
        auto* memory = static_cast<std::uint8_t*>(mmap(nullptr, Bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        auto entry = memoryEntry(Bytes);
        if (memory == MAP_FAILED || entry == MACH_PORT_NULL || !mapEntry(entry, memory, Bytes, PROT_READ | PROT_WRITE)) {
            std::printf("  mapping failed\n");
            return;
        }
        const auto before = footprint();
        std::memset(memory, 0, Bytes);
        const auto filled = footprint();
        mprotect(memory, Bytes, PROT_READ);
        const auto start = std::chrono::steady_clock::now();
        const char* outcome = release(way, memory, entry);
        const auto microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        const auto released = footprint();
        std::printf("  %s in %.0f us\n  before / zeroed / released    %7.1f / %.1f / %.1f MB, %zu pages in memory\n", outcome, microseconds, before, filled, released, residentPages(memory));
        const bool zeros = holds(memory, 0, Bytes, 0);
        mprotect(memory, Bytes, PROT_READ | PROT_WRITE);
        std::memset(memory, 0x5a, Quarter);
        std::printf("  after writing a quarter       %7.1f MB\n", footprint());
        const bool gpu = fillOnGpu(device, memory, Quarter, 0x33);
        const bool kept = holds(memory, 0, Quarter, 0x5a) && holds(memory, Quarter, 2 * Quarter, 0x33) && holds(memory, 2 * Quarter, Bytes, 0);
        std::printf("  zeros read back: %s, GPU ran: %s, contents right: %s\n  GIVES MEMORY BACK: %s\n", zeros ? "yes" : "NO", gpu ? "yes" : "NO", kept ? "yes" : "NO", filled - released > megabytes(Bytes) / 2 ? "YES" : "no");
        munmap(memory, Bytes);
        mach_port_deallocate(mach_task_self(), entry);
    }
}

void checkPieces(id<MTLDevice> device) {
    @autoreleasepool {
        constexpr std::size_t Piece = std::size_t{1} << 20u;
        constexpr std::size_t Pieces = Bytes / Piece;
        std::printf("5. pieces of 1 MB, renewed one by one\n");
        auto* memory = static_cast<std::uint8_t*>(mmap(nullptr, Bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        std::vector<mach_port_t> entries;
        for (std::size_t piece = 0; piece < Pieces; ++piece) {
            entries.push_back(memoryEntry(Piece));
            if (!mapEntry(entries.back(), memory + piece * Piece, Piece, PROT_READ | PROT_WRITE)) {
                std::printf("  mapping failed\n");
                return;
            }
        }
        std::memset(memory, 0, Bytes);
        id<MTLBuffer> imported = [device newBufferWithBytesNoCopy:memory length:Quarter options:MTLResourceStorageModeShared deallocator:nil];
        const auto filled = footprint();
        mprotect(memory + Quarter, Bytes - Quarter, PROT_READ);
        const auto start = std::chrono::steady_clock::now();
        bool renewed = imported != nil;
        for (std::size_t piece = Pieces / 4; piece < Pieces; ++piece) {
            const auto fresh = memoryEntry(Piece);
            renewed = renewed && mapEntry(fresh, memory + piece * Piece, Piece, PROT_READ);
            mach_port_deallocate(mach_task_self(), entries[piece]);
            entries[piece] = fresh;
        }
        const auto microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        const auto released = footprint();
        std::printf("  %.1f us a piece\n  zeroed / released             %7.1f / %.1f MB\n", microseconds / static_cast<double>(Pieces - Pieces / 4), filled, released);
        mprotect(memory + Quarter, Bytes - Quarter, PROT_READ | PROT_WRITE);
        std::memset(memory + 2 * Quarter, 0x5a, Quarter);
        const bool gpu = fillOnGpu(device, memory, Quarter, 0x33);
        const bool kept = holds(memory, 0, Quarter, 0) && holds(memory, Quarter, 2 * Quarter, 0x33) && holds(memory, 2 * Quarter, 3 * Quarter, 0x5a) && holds(memory, 3 * Quarter, Bytes, 0);
        std::printf("  GPU ran over all pieces: %s, contents right: %s\n  PIECES WORK: %s\n", gpu ? "yes" : "NO", kept ? "yes" : "NO", renewed && gpu && kept && filled - released > megabytes(Bytes) / 2 ? "YES" : "no");
        munmap(memory, Bytes);
        for (const auto entry : entries) mach_port_deallocate(mach_task_self(), entry);
    }
}

}

int main() {
    @autoreleasepool {
        std::printf("%s, page size %d\n", NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String, getpagesize());
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        std::printf("GPU: %s\n", device != nil ? device.name.UTF8String : "none");
        check(Way::ReusableElsewhere, "1. reusable, through a second mapping", device);
        check(Way::FreeElsewhere, "2. free, through a second mapping", device);
        check(Way::ReusableInPlace, "3. reusable, in place", device);
        check(Way::FreshMemory, "4. fresh memory", device);
        checkPieces(device);
    }
    return 0;
}
