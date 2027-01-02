#pragma once

#include <dlfcn.h>
#include <mach/mach.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace rx::player {

struct MachHost {
    static void* Allocate(std::size_t size) { return std::malloc(size); }
    static void Release(void* memory) { std::free(memory); }

    static bool Read(std::uint64_t address, void* value, std::size_t size) {
        vm_size_t copied = 0;
        return vm_read_overwrite(mach_task_self(), static_cast<vm_address_t>(address), size, reinterpret_cast<vm_address_t>(value), &copied) == KERN_SUCCESS && copied == size;
    }

    static bool Store(std::uint64_t address, const void* value, std::size_t size) {
        return vm_write(mach_task_self(), static_cast<vm_address_t>(address), reinterpret_cast<vm_offset_t>(value), static_cast<mach_msg_type_number_t>(size)) == KERN_SUCCESS;
    }

    static bool Wait(int milliseconds) {
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
        return true;
    }

    static int Function(std::uint64_t address) {
        using FindGuest = void* (*)(std::uint64_t);
        static const auto find = reinterpret_cast<FindGuest>(dlsym(RTLD_DEFAULT, "_ZN2rx9FindGuestEy"));
        return find == nullptr ? -1 : find(address) != nullptr;
    }

    class Out {
    public:
        Out& Text(const char* value) {
            text_ += value;
            return *this;
        }

        Out& Hex(std::uint64_t value) { return Number(" 0x%llx", value); }
        Out& Decimal(std::uint64_t value) { return Number(" %llu", value); }

        Out& Bytes(const std::uint8_t* bytes, std::uint32_t count) {
            for (std::uint32_t index = 0; index < count; ++index) Number("%02llx", bytes[index]);
            return *this;
        }

        void Write() {
            std::fprintf(stderr, "player: render settings: %s\n", text_.c_str());
            text_.clear();
        }

        static std::uint32_t Written() { return 0; }

    private:
        std::string text_;

        Out& Number(const char* form, std::uint64_t value) {
            char digits[32];
            std::snprintf(digits, sizeof(digits), form, static_cast<unsigned long long>(value));
            text_ += digits;
            return *this;
        }
    };
};

}
