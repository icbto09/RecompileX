#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class HeapPlaces {
public:
    using Logger = void (*)(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);

    static constexpr uint64_t Interval = uint64_t{512} << 10;

    static void Note(uint32_t type, uintptr_t first, uintptr_t second, uintptr_t third, uintptr_t result, uint32_t) {
        constexpr uint32_t Allocates = 2;
        constexpr uint32_t Releases = 4;
        constexpr uint32_t HasZone = 8;
        if ((type & HasZone) == 0) return;
        static_cast<void>(first);
        const bool allocates = (type & Allocates) != 0;
        const bool releases = (type & Releases) != 0;
        if (releases && second != 0) Release(second);
        if (allocates && result != 0) Allocate(result, releases ? third : second);
    }

    static uint64_t Seen() { return __atomic_load_n(&seen, __ATOMIC_RELAXED); }
    static uint64_t Returned() { return __atomic_load_n(&returned, __ATOMIC_RELAXED); }

    static void Write() {
        int count = 0;
        uint64_t total = 0;
        for (Group& group : groups) group = {};
        for (const Stack& stack : stacks) {
            const auto live = static_cast<int64_t>(__atomic_load_n(&stack.live, __ATOMIC_RELAXED));
            if (__atomic_load_n(&stack.ready, __ATOMIC_ACQUIRE) == 0 || live <= 0) continue;
            total += static_cast<uint64_t>(live);
            Add(stack, static_cast<uint64_t>(live), count);
        }
        Line line;
        line.Text(" heap places MB");
        line.Decimal(total >> 20);
        line.Text(" taken so far MB");
        line.Decimal(__atomic_load_n(&taken, __ATOMIC_RELAXED) >> 20);
        line.Text(" samples");
        line.Decimal(Seen());
        line.Text(" not kept");
        line.Decimal(__atomic_load_n(&dropped, __ATOMIC_RELAXED));
        line.Write();
        for (int shown = 0; shown < MostShown; ++shown) {
            Group* next = nullptr;
            for (int index = 0; index < count; ++index)
                if (!groups[index].shown && (next == nullptr || groups[index].live > next->live)) next = &groups[index];
            if (next == nullptr || next->live < SmallestShown) break;
            next->shown = true;
            line.Text(" heap place MB");
            line.Decimal(next->live >> 20);
            line.Text(" samples");
            line.Decimal(next->live / Interval);
            for (const uint64_t place : next->places)
                if (place != 0) Host::WriteCode(line, place);
            line.Write();
        }
    }

private:
    using Line = typename Host::Line;

    static constexpr uint64_t Busy = 1;
    static constexpr uint32_t Buckets = 4096;
    static constexpr uint32_t Ways = 16;
    static constexpr uint32_t Filters = 65536;
    static constexpr uint32_t MostStacks = 8192;
    static constexpr int Depth = 20;
    static constexpr int Kept = 5;
    static constexpr int MostGroups = 1024;
    static constexpr int MostShown = 24;
    static constexpr uint64_t SmallestShown = uint64_t{4} << 20;

    struct Slot {
        uint64_t address;
        uint32_t stack;
        uint32_t kilobytes;
    };
    struct Stack {
        uint64_t hash;
        uint64_t live;
        uint32_t ready;
        uint32_t count;
        uint64_t frames[Depth];
    };
    struct Group {
        uint64_t live = 0;
        uint64_t key[Kept] = {};
        uint64_t places[Kept] = {};
        bool shown = false;
    };

    static inline Slot slots[Buckets][Ways];
    static inline uint8_t filters[Filters];
    static inline Stack stacks[MostStacks];
    static inline Group groups[MostGroups];
    static inline uint64_t seen = 0;
    static inline uint64_t taken = 0;
    static inline uint64_t returned = 0;
    static inline uint64_t dropped = 0;

    static uint64_t Mix(uint64_t value) {
        value ^= value >> 33;
        value *= 0xff51afd7ed558ccdull;
        value ^= value >> 33;
        value *= 0xc4ceb9fe1a85ec53ull;
        return value ^ value >> 33;
    }

    static uint8_t& Filter(uint64_t hash) { return filters[hash & (Filters - 1)]; }
    static Slot* Bucket(uint64_t hash) { return slots[hash >> 16 & (Buckets - 1)]; }

    static void Allocate(uint64_t address, uint64_t size) {
        const uint64_t hash = Mix(address);
        if (size < Interval && (hash >> 32) * Interval >= size << 32) return;
        const uint64_t weight = size < Interval ? Interval : size;
        __atomic_fetch_add(&seen, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&taken, weight, __ATOMIC_RELAXED);
        uint64_t frames[Depth] = {};
        const int count = Host::Stack(frames, Depth);
        Stack* const stack = Place(frames, count);
        uint8_t& filter = Filter(hash);
        if (stack == nullptr || __atomic_load_n(&filter, __ATOMIC_RELAXED) >= 200) {
            __atomic_fetch_add(&dropped, 1, __ATOMIC_RELAXED);
            return;
        }
        Slot* const bucket = Bucket(hash);
        for (uint32_t way = 0; way < Ways; ++way) {
            Slot& slot = bucket[way];
            uint64_t empty = 0;
            if (!__atomic_compare_exchange_n(&slot.address, &empty, Busy, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
            slot.stack = static_cast<uint32_t>(stack - stacks);
            slot.kilobytes = static_cast<uint32_t>(weight >> 10);
            __atomic_fetch_add(&stack->live, weight >> 10 << 10, __ATOMIC_RELAXED);
            __atomic_fetch_add(&filter, 1, __ATOMIC_RELAXED);
            __atomic_store_n(&slot.address, address, __ATOMIC_RELEASE);
            return;
        }
        __atomic_fetch_add(&dropped, 1, __ATOMIC_RELAXED);
    }

    static void Release(uint64_t address) {
        const uint64_t hash = Mix(address);
        uint8_t& filter = Filter(hash);
        if (__atomic_load_n(&filter, __ATOMIC_RELAXED) == 0) return;
        Slot* const bucket = Bucket(hash);
        for (uint32_t way = 0; way < Ways; ++way) {
            Slot& slot = bucket[way];
            uint64_t expected = address;
            if (__atomic_load_n(&slot.address, __ATOMIC_RELAXED) != address || !__atomic_compare_exchange_n(&slot.address, &expected, Busy, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
            __atomic_fetch_sub(&stacks[slot.stack].live, uint64_t{slot.kilobytes} << 10, __ATOMIC_RELAXED);
            __atomic_fetch_sub(&filter, 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&returned, 1, __ATOMIC_RELAXED);
            __atomic_store_n(&slot.address, uint64_t{0}, __ATOMIC_RELEASE);
            return;
        }
    }

    static Stack* Place(const uint64_t* frames, int count) {
        uint64_t hash = static_cast<uint64_t>(count) + 1;
        for (int index = 0; index < count; ++index) hash = Mix(hash ^ frames[index]);
        if (hash == 0) hash = 1;
        for (uint32_t probe = 0; probe < 64; ++probe) {
            Stack& stack = stacks[(hash + probe) & (MostStacks - 1)];
            uint64_t found = __atomic_load_n(&stack.hash, __ATOMIC_ACQUIRE);
            if (found == 0 && __atomic_compare_exchange_n(&stack.hash, &found, hash, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                for (int index = 0; index < count; ++index) stack.frames[index] = frames[index];
                stack.count = static_cast<uint32_t>(count);
                __atomic_store_n(&stack.ready, 1, __ATOMIC_RELEASE);
                return &stack;
            }
            if (found == hash) return &stack;
        }
        return nullptr;
    }

    static void Add(const Stack& stack, uint64_t live, int& count) {
        Group wanted;
        int kept = 0;
        uint64_t before = 0;
        for (uint32_t index = 0; index < stack.count && kept < Kept; ++index) {
            const uint64_t frame = stack.frames[index];
            if (Host::System(frame)) {
                if (kept == 0) before = frame;
                continue;
            }
            if (kept == 0 && before != 0) {
                wanted.key[kept] = Host::Symbol(before);
                wanted.places[kept++] = before;
            }
            wanted.key[kept] = Host::Symbol(frame);
            wanted.places[kept++] = frame;
        }
        for (uint32_t index = 2; kept == 0 && index < stack.count && index < 2 + Kept; ++index) {
            wanted.key[index - 2] = Host::Symbol(stack.frames[index]);
            wanted.places[index - 2] = stack.frames[index];
        }
        int at = 0;
        for (; at < count; ++at) {
            bool same = true;
            for (int index = 0; index < Kept; ++index) same = same && groups[at].key[index] == wanted.key[index];
            if (same) break;
        }
        if (at == MostGroups) at = MostGroups - 1;
        else if (at == count) groups[count++] = wanted;
        groups[at].live += live;
    }
};

}
