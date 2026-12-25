#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

struct MemoryRegion {
    uint64_t begin = 0;
    uint64_t bytes = 0;
    uint64_t resident = 0;
    uint64_t dirty = 0;
    uint64_t swapped = 0;
    uint32_t tag = 0;
    uint32_t share = 0;

    uint64_t Own() const { return dirty + swapped; }
};

template <typename Host>
class MemoryMap {
public:
    static void Write() {
        constexpr uint64_t Millisecond = 1000000;
        const uint64_t began = Host::Now();
        groupCount = 0;
        regionCount = 0;
        for (MemoryRegion& region : largest) region = {};
        uint64_t address = 0;
        MemoryRegion region;
        while (Host::Region(address, region)) {
            address = region.begin + region.bytes;
            ++regionCount;
            Add(region);
            Keep(region);
        }
        Line line;
        line.Text(" memory map regions");
        line.Decimal(regionCount);
        line.Text(" ms");
        line.Decimal((Host::Now() - began) / Millisecond);
        uint64_t used = 0;
        uint64_t taken = 0;
        if (Host::Heap(used, taken)) {
            Megabytes(line, " heap used MB", used);
            Megabytes(line, " heap taken MB", taken);
        }
        line.Write();
        for (int shown = 0; shown < MostShown; ++shown) {
            Group* next = nullptr;
            for (int index = 0; index < groupCount; ++index)
                if (!groups[index].shown && (next == nullptr || groups[index].total.Own() > next->total.Own())) next = &groups[index];
            if (next == nullptr || next->total.Own() < SmallestShown) break;
            next->shown = true;
            line.Text(" memory of kind");
            Describe(line, next->total);
            line.Text(" regions");
            line.Decimal(next->regions);
            line.Write();
        }
        for (const MemoryRegion& each : largest) {
            if (each.Own() < SmallestShown) break;
            line.Text(" memory region");
            line.Hex(each.begin);
            line.Text(" kind");
            Describe(line, each);
            line.Write();
        }
    }

private:
    using Line = typename Host::Line;
    struct Group {
        MemoryRegion total;
        uint64_t regions = 0;
        bool shown = false;
    };

    static void Megabytes(Line& line, const char* name, uint64_t bytes) {
        line.Text(name);
        line.Decimal(bytes >> 20);
    }

    static void Describe(Line& line, const MemoryRegion& region) {
        line.Decimal(region.tag);
        line.Text(" shared");
        line.Decimal(region.share);
        Megabytes(line, " size MB", region.bytes);
        Megabytes(line, " resident MB", region.resident);
        Megabytes(line, " written MB", region.dirty);
        Megabytes(line, " compressed MB", region.swapped);
    }

    static void Add(const MemoryRegion& region) {
        int index = 0;
        while (index < groupCount && (groups[index].total.tag != region.tag || groups[index].total.share != region.share)) ++index;
        if (index == MostGroups) return;
        if (index == groupCount) {
            groups[groupCount++] = {};
            groups[index].total.tag = region.tag;
            groups[index].total.share = region.share;
        }
        Group& group = groups[index];
        ++group.regions;
        group.total.bytes += region.bytes;
        group.total.resident += region.resident;
        group.total.dirty += region.dirty;
        group.total.swapped += region.swapped;
    }

    static void Keep(const MemoryRegion& region) {
        int at = MostLargest;
        while (at > 0 && largest[at - 1].Own() < region.Own()) --at;
        if (at == MostLargest) return;
        for (int index = MostLargest - 1; index > at; --index) largest[index] = largest[index - 1];
        largest[at] = region;
    }

    static constexpr int MostGroups = 256;
    static constexpr int MostShown = 20;
    static constexpr int MostLargest = 12;
    static constexpr uint64_t SmallestShown = uint64_t{8} << 20;
    static inline Group groups[MostGroups];
    static inline MemoryRegion largest[MostLargest];
    static inline int groupCount = 0;
    static inline uint64_t regionCount = 0;
};

}
