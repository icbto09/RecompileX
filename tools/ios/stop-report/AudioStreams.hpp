#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class AudioStreams {
public:
    static bool Install() {
        openStream = reinterpret_cast<Open>(Host::Find("AudioQueueNewOutput"));
        return openStream != nullptr && Host::RedirectOpen(reinterpret_cast<const void*>(OpenStream));
    }

    static uint64_t LoadedAddress(const uint32_t* code, uint64_t place) {
        const uint32_t page = code[0];
        const uint32_t load = code[1];
        if ((page & 0x9f000000) != 0x90000000 || (load & 0xffc00000) != 0xf9400000 || (page & 31) != (load >> 5 & 31)) return 0;
        const uint64_t bits = (page >> 5 & 0x7ffff) << 2 | (page >> 29 & 3);
        const int64_t pages = static_cast<int64_t>(bits << 43) >> 43;
        return (place & ~uint64_t{0xfff}) + static_cast<uint64_t>(pages * 4096) + (load >> 10 & 0xfff) * 8;
    }

    static bool AllowSeveral(uint32_t* flags) {
        constexpr uint32_t Expected[] = {1, 1, 1, 1, 0, 1};
        for (int index = 0; index < 6; ++index)
            if (__atomic_load_n(flags + index, __ATOMIC_ACQUIRE) != Expected[index]) return false;
        __atomic_store_n(flags + OnlyDefaultOutput, 0, __ATOMIC_RELEASE);
        return true;
    }

private:
    using Line = typename Host::Line;
    using Open = int (*)(const void*, void*, void*, void*, const void*, uint32_t, void**);

    static constexpr int OnlyDefaultOutput = 2;
    static constexpr uint64_t FlagsAfterName = 136;

    static inline Open openStream = nullptr;
    static inline uint64_t opened = 0;

    static int OpenStream(const void* format, void* callback, void* argument, void* loop, const void* mode, uint32_t options, void** stream) {
        const uint64_t number = __atomic_add_fetch(&opened, 1, __ATOMIC_RELAXED);
        Line line;
        if (number == 1) {
            const auto* const code = static_cast<const uint32_t*>(Host::DriverName());
            const uint64_t name = code != nullptr ? LoadedAddress(code, reinterpret_cast<uint64_t>(code)) : 0;
            const bool allowed = name != 0 && AllowSeveral(reinterpret_cast<uint32_t*>(name + FlagsAfterName));
            line.Text(allowed ? " several audio streams allowed" : " several audio streams not allowed");
            line.Write();
        }
        const int result = openStream(format, callback, argument, loop, mode, options, stream);
        line.Text(" audio stream");
        line.Decimal(number);
        line.Text(" opened with");
        line.Decimal(static_cast<uint32_t>(result));
        line.Write();
        return result;
    }
};

}
