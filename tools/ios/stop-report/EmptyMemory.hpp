#pragma once

#include "MemoryMap.hpp"
#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class EmptyMemory {
public:
    static void Write() {
        constexpr uint64_t Millisecond = 1000000;
        const uint64_t began = Host::Now();
        for (Size& size : sizes) size = Size{size.bytes};
        for (Largest& each : largest) each = {};
        uint64_t mapped = 0;
        uint64_t present = 0;
        uint64_t unread = 0;
        uint64_t address = 0;
        MemoryRegion region;
        while (Host::Region(address, region)) {
            address = region.begin + region.bytes;
            if (region.tag != 0 || region.share != TrulyShared) continue;
            Largest scanned{region.begin, region.bytes};
            for (uint64_t at = region.begin; at < address;) {
                const uint64_t left = (address - at) / PageBytes;
                const size_t pages = left < MostPages ? static_cast<size_t>(left) : MostPages;
                if (pages == 0) break;
                const bool known = Host::Present(at, pages, states);
                for (size_t page = 0; page < pages; ++page, at += PageBytes) {
                    const State state = !known ? State::Unread : states[page] == 0 ? State::Absent : Read(at);
                    if (state == State::Unread) unread += PageBytes;
                    if (state != State::Absent) present += PageBytes;
                    if (state == State::Empty) scanned.empty += PageBytes;
                    if (state != State::Absent) Count(at, state == State::Empty);
                }
            }
            mapped += region.bytes;
            Keep(scanned);
        }
        for (Size& size : sizes) Close(size);
        Line line;
        line.Text(" title memory mapped MB");
        line.Decimal(mapped >> 20);
        line.Text(" present MB");
        line.Decimal(present >> 20);
        line.Text(" unread MB");
        line.Decimal(unread >> 20);
        for (const Size& size : sizes) {
            line.Text(" empty in blocks of KB");
            line.Decimal(size.bytes >> 10);
            line.Text(" MB");
            line.Decimal(size.empty >> 20);
        }
        line.Text(" ms");
        line.Decimal((Host::Now() - began) / Millisecond);
        line.Write();
        for (const Largest& each : largest) {
            if ((each.empty >> 20) == 0) break;
            line.Text(" title memory region");
            line.Hex(each.begin);
            line.Text(" size MB");
            line.Decimal(each.bytes >> 20);
            line.Text(" empty MB");
            line.Decimal(each.empty >> 20);
            line.Write();
        }
    }

    static constexpr uint64_t PageBytes = 16384;
    static constexpr uint32_t TrulyShared = 5;

private:
    using Line = typename Host::Line;
    enum class State { Absent, Unread, Empty, Used };
    struct Size {
        uint64_t bytes = 0;
        uint64_t block = ~uint64_t{0};
        uint64_t open = 0;
        uint64_t empty = 0;
        bool used = false;
    };
    struct Largest {
        uint64_t begin = 0;
        uint64_t bytes = 0;
        uint64_t empty = 0;
    };

    static State Read(uint64_t address) {
        if (!Host::Copy(address, words, ProbeBytes)) return State::Unread;
        if (!Zero(ProbeBytes)) return State::Used;
        if (!Host::Copy(address, words, PageBytes)) return State::Unread;
        return Zero(PageBytes) ? State::Empty : State::Used;
    }

    static bool Zero(uint64_t bytes) {
        for (uint64_t index = 0; index < bytes / sizeof(uint64_t); ++index)
            if (words[index] != 0) return false;
        return true;
    }

    static void Close(Size& size) {
        if (!size.used) size.empty += size.open;
        size.open = 0;
        size.used = false;
    }

    static void Count(uint64_t address, bool empty) {
        for (Size& size : sizes) {
            const uint64_t block = address / size.bytes;
            if (block != size.block) Close(size);
            size.block = block;
            size.open += PageBytes;
            size.used = size.used || !empty;
        }
    }

    static void Keep(const Largest& region) {
        int at = MostLargest;
        while (at > 0 && largest[at - 1].empty < region.empty) --at;
        if (at == MostLargest) return;
        for (int index = MostLargest - 1; index > at; --index) largest[index] = largest[index - 1];
        largest[at] = region;
    }

    static constexpr size_t MostPages = 4096;
    static constexpr uint64_t ProbeBytes = 256;
    static constexpr int MostLargest = 6;
    static inline uint64_t words[PageBytes / sizeof(uint64_t)];
    static inline unsigned char states[MostPages];
    static inline Size sizes[] = {{PageBytes}, {uint64_t{64} << 10}, {uint64_t{1} << 20}, {uint64_t{4} << 20}, {uint64_t{16} << 20}};
    static inline Largest largest[MostLargest];
};

}
