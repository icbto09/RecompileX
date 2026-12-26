#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr std::size_t Bytes = std::size_t{64} << 20u;
constexpr std::size_t Quarter = Bytes / 4;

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

int temporaryFile() {
    const std::string path = std::string(NSTemporaryDirectory().UTF8String) + "recompilex-memory-check";
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (file >= 0) unlink(path.c_str());
    return file;
}

double milliseconds(const std::function<void()>& work) {
    const auto start = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void checkFile(id<MTLDevice> device) {
    @autoreleasepool {
        constexpr std::size_t Piece = std::size_t{1} << 20u;
        std::printf("6. memory backed by a file, every fourth piece without one\n");
        const int file = temporaryFile();
        if (file < 0 || ftruncate(file, static_cast<off_t>(Bytes)) != 0) {
            std::printf("  the file failed: %s\n", std::strerror(errno));
            return;
        }
        auto* plain = static_cast<std::uint8_t*>(mmap(nullptr, Bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        const auto plainTime = milliseconds([&] { std::memset(plain, 1, Bytes); });
        munmap(plain, Bytes);
        auto* memory = static_cast<std::uint8_t*>(mmap(nullptr, Bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        std::vector<mach_port_t> entries;
        bool mapped = true;
        for (std::size_t piece = 0; piece < Bytes / Piece; ++piece) {
            auto* at = memory + piece * Piece;
            if (piece % 4 == 3) {
                entries.push_back(memoryEntry(Piece));
                mapped = mapped && mapEntry(entries.back(), at, Piece, PROT_READ | PROT_WRITE);
            } else {
                mapped = mapped && mmap(at, Piece, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, file, static_cast<off_t>(piece * Piece)) == at;
            }
        }
        if (!mapped) {
            std::printf("  mapping failed: %s\n", std::strerror(errno));
            return;
        }
        const auto before = footprint();
        const auto fileTime = milliseconds([&] { std::memset(memory, 0x11, Bytes); });
        const auto filled = footprint();
        std::printf("  before / filled             %7.1f / %.1f MB\n  filling plain / file memory %7.1f / %.1f ms\n", before, filled, plainTime, fileTime);
        const bool gpu = fillOnGpu(device, memory, Quarter, 0x33);
        const bool kept = holds(memory, 0, Quarter, 0x11) && holds(memory, Quarter, 2 * Quarter, 0x33) && holds(memory, 2 * Quarter, Bytes, 0x11);
        std::vector<std::uint8_t> stored(Piece);
        const auto read = pread(file, stored.data(), stored.size(), static_cast<off_t>(Quarter));
        const bool shared = read == static_cast<ssize_t>(stored.size()) && holds(stored.data(), 0, stored.size(), 0x33);
        std::printf("  GPU ran: %s, contents right: %s, the file sees them: %s\n  FILE MEMORY WORKS: %s\n", gpu ? "yes" : "NO", kept ? "yes" : "NO", shared ? "yes" : "NO", gpu && kept && filled - before < megabytes(Bytes) / 2 ? "YES" : "no");
        munmap(memory, Bytes);
        close(file);
        for (const auto entry : entries) mach_port_deallocate(mach_task_self(), entry);
    }
}

}

int main() {
    @autoreleasepool {
        std::printf("%s, page size %d\n", NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String, getpagesize());
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        std::printf("GPU: %s\n", device != nil ? device.name.UTF8String : "none");
        checkPieces(device);
        checkFile(device);
    }
    return 0;
}
