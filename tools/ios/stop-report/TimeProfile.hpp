#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

struct ThreadUse {
    uint64_t nanoseconds = 0;
    int priority = 0;
    char name[64] = {};
};

template <typename Host>
class TimeProfile {
public:
    static constexpr int Levels = 8;

    static bool Same(const uint64_t* left, const uint64_t* right) {
        for (int index = 0; index < Levels; ++index)
            if (left[index] != right[index]) return false;
        return true;
    }

    static void Sample(uint64_t length) {
        constexpr uint64_t Millisecond = 1000000;
        constexpr uint64_t Settle = 200 * Millisecond;
        constexpr unsigned int Pause = 10000;
        static Table table;
        table.Clear();
        const uint64_t began = Host::Now();
        const int count = Host::Threads(ports, MostThreads);
        for (int index = 0; index < count; ++index) first[index] = Use(index);
        Host::Sleep(static_cast<unsigned int>(Settle / 1000));
        for (int index = 0; index < count; ++index) recent[index] = Host::Used(ports[index], uses[index]) ? Since(uses[index].nanoseconds, first[index]) + (Host::Wanted(uses[index].name) ? length : 0) : 0;
        const int chosen = Choose(recent, count);
        while (Host::Now() - began < length) {
            for (int at = 0; at < chosen; ++at) Take(table, at);
            Host::Sleep(Pause);
        }
        const uint64_t passed = Host::Now() - began;
        uint64_t total = 0;
        for (int index = 0; index < count; ++index) {
            recent[index] = Since(Use(index), first[index]);
            total += recent[index];
        }
        Line line;
        line.Text(" time over ms");
        line.Decimal(passed / Millisecond);
        line.Text(" threads");
        line.Decimal(static_cast<uint64_t>(count));
        line.Text(" cores used percent");
        line.Decimal(total * 100 / passed);
        line.Text(" places not kept");
        line.Decimal(table.dropped);
        line.Write();
        for (int at = 0; at < chosen; ++at) Report(table, at, passed);
    }

    struct Place {
        uint32_t count = 0;
        int16_t thread = -1;
        bool running = false;
        uint64_t code[Levels] = {};

        bool Is(int owner, bool runs, const uint64_t* wanted) const {
            return thread == owner && running == runs && Same(code, wanted);
        }
    };

    struct Table {
        static constexpr uint32_t Places = 4096;
        Place places[Places];
        uint32_t used = 0;
        uint64_t dropped = 0;

        void Clear() {
            for (Place& place : places) place = {};
            used = 0;
            dropped = 0;
        }

        void Add(int thread, bool running, const uint64_t* code) {
            uint64_t mixed = static_cast<uint64_t>(thread) * 2 + (running ? 1 : 0);
            for (int index = 0; index < Levels; ++index) mixed = (mixed ^ code[index]) * 0x9e3779b97f4a7c15, mixed ^= mixed >> 29;
            for (uint32_t step = 0; step < Places; ++step) {
                Place& place = places[(mixed + step) % Places];
                if (place.count != 0 && !place.Is(thread, running, code)) continue;
                if (place.count == 0) {
                    if (used >= Places - Places / 8) break;
                    ++used;
                    place.thread = static_cast<int16_t>(thread);
                    place.running = running;
                    for (int index = 0; index < Levels; ++index) place.code[index] = code[index];
                }
                ++place.count;
                return;
            }
            ++dropped;
        }
    };

private:
    using Line = typename Host::Line;

    static constexpr int MostThreads = 256;
    static constexpr int MostChosen = 12;
    static constexpr int MostFrames = 24;
    static constexpr int MostMerged = 48;
    static constexpr int MostShown = 7;
    static constexpr uint64_t Block = 128;

    struct Sum {
        uint32_t count;
        uint64_t code[Levels];
        uint64_t symbol[Levels];
    };

    static inline unsigned int ports[MostThreads];
    static inline uint64_t first[MostThreads];
    static inline uint64_t recent[MostThreads];
    static inline ThreadUse uses[MostThreads];
    static inline int choice[MostChosen];
    static inline uint32_t samples[MostChosen];
    static inline uint32_t runs[MostChosen];

    static uint64_t Since(uint64_t now, uint64_t before) { return now > before ? now - before : 0; }

    static uint64_t Use(int index) { return Host::Used(ports[index], uses[index]) ? uses[index].nanoseconds : 0; }

    static int Choose(const uint64_t* spent, int count) {
        int chosen = 0;
        for (int index = 0; index < count; ++index) {
            if (Host::Own(ports[index])) continue;
            int at = chosen < MostChosen ? chosen : MostChosen;
            while (at > 0 && spent[choice[at - 1]] < spent[index]) {
                if (at < MostChosen) choice[at] = choice[at - 1];
                --at;
            }
            if (at < MostChosen) choice[at] = index;
            if (chosen < MostChosen) ++chosen;
        }
        for (int at = 0; at < chosen; ++at) samples[at] = runs[at] = 0;
        return chosen;
    }

    static void Take(Table& table, int at) {
        uint64_t frames[MostFrames];
        bool running = false;
        const int count = Host::Stack(ports[choice[at]], frames, MostFrames, running);
        if (count == 0) return;
        ++samples[at];
        if (running) ++runs[at];
        uint64_t code[Levels] = {};
        int kept = 0;
        if (running) code[kept++] = frames[0] / Block * Block;
        const bool alone = running && !Host::System(frames[0]);
        const int most = running ? 2 : Levels;
        for (int index = 1; index < count && kept < most && !alone; ++index)
            if (!Host::System(frames[index]) && (kept == 0 || code[kept - 1] != frames[index])) code[kept++] = frames[index];
        if (kept == 0) code[0] = frames[0];
        table.Add(at, running, code);
    }

    static int Merge(const Table& table, int at, bool running, Sum* sums) {
        static uint32_t largest[MostMerged];
        int found = 0;
        for (uint32_t index = 0; index < Table::Places; ++index) {
            const Place& place = table.places[index];
            if (place.count == 0 || place.thread != at || place.running != running) continue;
            int slot = found < MostMerged ? found : MostMerged;
            while (slot > 0 && table.places[largest[slot - 1]].count < place.count) {
                if (slot < MostMerged) largest[slot] = largest[slot - 1];
                --slot;
            }
            if (slot < MostMerged) largest[slot] = index;
            if (found < MostMerged) ++found;
        }
        int merged = 0;
        for (int index = 0; index < found; ++index) {
            const Place& place = table.places[largest[index]];
            Sum sum{place.count, {}, {}};
            for (int part = 0; part < Levels; ++part) {
                sum.code[part] = place.code[part];
                sum.symbol[part] = place.code[part] != 0 ? Host::Symbol(place.code[part]) : 0;
            }
            int same = 0;
            while (same < merged && !Same(sums[same].symbol, sum.symbol)) ++same;
            if (same == merged) sums[merged++] = sum;
            else sums[same].count += sum.count;
        }
        for (int index = 1; index < merged; ++index) {
            const Sum moved = sums[index];
            int slot = index;
            for (; slot > 0 && sums[slot - 1].count < moved.count; --slot) sums[slot] = sums[slot - 1];
            sums[slot] = moved;
        }
        return merged;
    }

    static void Places(const Table& table, int at, bool running) {
        Sum sums[MostMerged];
        const int count = Merge(table, at, running, sums);
        Line line;
        for (int index = 0; index < count && index < MostShown; ++index) {
            const uint64_t share = static_cast<uint64_t>(sums[index].count) * 100 / samples[at];
            if (share == 0) break;
            line.Text(running ? "   runs percent" : "   waits percent");
            line.Decimal(share);
            for (int part = 0; part < Levels; ++part)
                if (sums[index].code[part] != 0) Host::WriteCode(line, sums[index].code[part]);
            line.Write();
        }
    }

    static void Report(const Table& table, int at, uint64_t passed) {
        const int index = choice[at];
        const uint64_t share = recent[index] * 100 / passed;
        if (samples[at] == 0 || share == 0) return;
        Line line;
        line.Text(" time of thread \"");
        line.Text(uses[index].name);
        line.Text("\" percent of a core");
        line.Decimal(share);
        line.Text(" running percent");
        line.Decimal(static_cast<uint64_t>(runs[at]) * 100 / samples[at]);
        line.Text(" of samples");
        line.Decimal(samples[at]);
        line.Text(" priority");
        line.Decimal(static_cast<uint64_t>(uses[index].priority));
        line.Write();
        Places(table, at, true);
        Places(table, at, false);
    }
};

}
