#include "prx/libSceAgcDriver/Graphics/include/UnusedMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace AgcDriver::Graphics {

namespace {

using GuestAllocations::Use;
using GuestAllocations::UseEntry;
using GuestAllocations::UseSpan;
using Spans = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

constexpr std::uint64_t BlockBytes = 65536;
constexpr std::uint64_t DefaultCellBytes = std::uint64_t{2} << 20u;

struct Monitor {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t watchBegin = 0;
    std::uint64_t watchEnd = 0;
};

struct Stamp {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t generation = 0;
};

struct State {
    AgcDriver::Mutex mutex;
    std::uint64_t listed = 0;
    std::uint64_t guardedWrites = 0;
    std::vector<Monitor> monitors;
    std::vector<Stamp> stamps;
    std::unordered_map<std::uint64_t, std::uint64_t> known;
    std::vector<UseEntry> entries;
    UnusedMemoryCounts counts;
    std::uint32_t largeAccesses = 0;
    std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
};

State& Shared() {
    static auto* state = new State;
    return *state;
}

std::uint64_t environmentBytes(const char* name, std::uint64_t missing) {
    const char* value = std::getenv(name);
    return value != nullptr ? std::strtoull(value, nullptr, 10) << 20u : missing;
}

std::atomic<std::uint64_t> thresholdBytes{environmentBytes("APS5_UNUSED_MEMORY_FROM_MIB", 0)};
std::atomic<std::uint64_t> configuredCellBytes{DefaultCellBytes};
std::atomic<bool> crossed{false};
std::atomic<std::uint64_t> unusedBytes{0};

std::uint64_t cellOf(std::uint64_t address) {
    const auto bytes = configuredCellBytes.load(std::memory_order_relaxed);
    return address / bytes * bytes;
}

bool continues(const UseEntry& before, const UseEntry& after) {
    return before.address + before.bytes == after.address && before.access == after.access;
}

bool probeTouched(std::uint64_t begin, std::uint64_t end, std::vector<bool>& touched) {
#ifdef _WIN32
    static_cast<void>(begin);
    static_cast<void>(end);
    static_cast<void>(touched);
    return false;
#else
    constexpr std::size_t MostPages = 4096;
    static const auto page = static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE));
#ifdef __APPLE__
    std::array<char, MostPages> states{};
    constexpr int Touched = MINCORE_INCORE | MINCORE_REFERENCED | MINCORE_MODIFIED | MINCORE_REFERENCED_OTHER | MINCORE_MODIFIED_OTHER | MINCORE_PAGED_OUT;
#else
    std::array<unsigned char, MostPages> states{};
    constexpr int Touched = 1;
#endif
    const auto firstBlock = begin / BlockBytes;
    for (auto at = begin / page * page; at < end;) {
        const auto pages = std::min<std::uint64_t>(MostPages, (end - at + page - 1) / page);
        if (::mincore(reinterpret_cast<void*>(at), static_cast<std::size_t>(pages * page), states.data()) != 0) return false;
        for (std::uint64_t index = 0; index < pages; ++index) {
            if ((states[static_cast<std::size_t>(index)] & Touched) == 0) continue;
            touched[static_cast<std::size_t>(std::max(at + index * page, begin) / BlockBytes - firstBlock)] = true;
        }
        at += pages * page;
    }
    return true;
#endif
}

void appendSpan(std::vector<UseSpan>& spans, const State& state, std::size_t first, std::size_t last, std::uint64_t begin, std::uint64_t end, Use use) {
    for (auto index = first; index <= last; ++index) {
        const auto& entry = state.entries[index];
        const auto from = std::max(begin, entry.address);
        const auto to = std::min(end, entry.address + entry.bytes);
        if (from < to) spans.push_back({from, to, entry.serial, use});
    }
}

bool guard(std::uint64_t begin, std::uint64_t end, bool guarded) {
    return GuestWriteWatch::GuestWriteWatchGuard_nid_no_patch(static_cast<std::uintptr_t>(begin), static_cast<std::size_t>(end - begin), guarded);
}

bool recognized(const State& state, const UseEntry& entry) {
    const auto found = state.known.find(entry.address);
    return found != state.known.end() && found->second == entry.serial;
}

bool unsettled(const State& state, const UseEntry& entry) {
    return entry.candidate && entry.use == Use::Unsettled && !recognized(state, entry);
}

bool listMonitors(State& state) {
    const auto previous = std::exchange(state.stamps, {});
    state.monitors.clear();
    std::vector<UseSpan> changes;
    std::uint64_t mapped = 0;
    GuestAllocations::GuestAllocationsUseEntries_nid_no_patch(state.entries, state.listed, mapped);
    const auto& entries = state.entries;
    const auto keepStamps = [&](std::uint64_t begin, std::uint64_t end) {
        const auto kept = state.stamps.size();
        auto reached = begin;
        for (auto it = std::lower_bound(previous.begin(), previous.end(), begin, [](const Stamp& stamp, std::uint64_t address) { return stamp.end <= address; }); it != previous.end() && it->begin <= reached && reached < end; ++it) {
            const auto to = std::min(end, it->end);
            state.stamps.push_back({reached, to, it->generation});
            reached = to;
        }
        if (reached == end) return true;
        state.stamps.resize(kept);
        return false;
    };
    std::uint64_t bytes = 0;
    bool fresh = false;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        fresh = fresh || unsettled(state, entries[index]);
        if (entries[index].use != Use::Unused) continue;
        const auto first = index;
        while (index + 1 < entries.size() && entries[index + 1].use == Use::Unused && continues(entries[index], entries[index + 1])) ++index;
        const auto begin = entries[first].address;
        const auto end = entries[index].address + entries[index].bytes;
        const auto* before = first > 0 && continues(entries[first - 1], entries[first]) ? &entries[first - 1] : nullptr;
        const auto* after = index + 1 < entries.size() && continues(entries[index], entries[index + 1]) ? &entries[index + 1] : nullptr;
        const auto marginBefore = before != nullptr && before->use == Use::Margin ? std::min(before->bytes, UnusedMemoryMarginBytes) : 0;
        const auto marginAfter = after != nullptr && after->use == Use::Margin ? std::min(after->bytes, UnusedMemoryMarginBytes) : 0;
        const auto cutBefore = before != nullptr && marginBefore == 0 ? UnusedMemoryMarginBytes : 0;
        const auto cutAfter = after != nullptr && marginAfter == 0 ? UnusedMemoryMarginBytes : 0;
        if (end - begin < cutBefore + cutAfter + BlockBytes || !keepStamps(begin - marginBefore, end + marginAfter)) {
            changes.push_back({begin, end, 0, Use::Used});
            guard(begin, end, false);
            continue;
        }
        if (cutBefore != 0) changes.push_back({begin, begin + cutBefore, 0, Use::Margin});
        if (cutAfter != 0) changes.push_back({end - cutAfter, end, 0, Use::Margin});
        state.monitors.push_back({begin + cutBefore, end - cutAfter, begin - marginBefore, end + marginAfter});
        bytes += end - cutAfter - begin - cutBefore;
    }
    const bool changed = !changes.empty() && GuestAllocations::GuestAllocationsSetUse_nid_no_patch(changes);
    if (changed || fresh) state.listed = 0;
    state.counts.unusedBytes = bytes;
    state.counts.spans = state.monitors.size();
    unusedBytes.store(bytes, std::memory_order_release);
    return changed;
}

void relist(State& state) {
    for (int attempt = 0; attempt < 4 && listMonitors(state); ++attempt) {}
}

void takeIntoUse(State& state, const Spans& spans, std::uint64_t& bytes, std::uint64_t* changes) {
    if (spans.empty()) return;
    std::vector<UseSpan> used;
    for (const auto& [begin, end] : spans) {
        used.push_back({begin, end, 0, Use::Used});
        guard(begin, end, false);
        bytes += end - begin;
    }
    if (changes != nullptr) ++*changes;
    GuestAllocations::GuestAllocationsSetUse_nid_no_patch(used);
    relist(state);
}

void addCells(const Monitor& monitor, std::uint64_t begin, std::uint64_t end, Spans& spans) {
    const auto cellBytes = configuredCellBytes.load(std::memory_order_relaxed);
    auto from = std::max(cellOf(begin), monitor.begin);
    auto to = std::min(cellOf(end - 1) + cellBytes, monitor.end);
    if (from >= monitor.end) from = std::max(cellOf(monitor.end - 1), monitor.begin);
    if (to <= monitor.begin) to = std::min(cellOf(monitor.begin) + cellBytes, monitor.end);
    if (!spans.empty() && from <= spans.back().second) {
        spans.back().first = std::min(spans.back().first, from);
        spans.back().second = std::max(spans.back().second, to);
    } else spans.emplace_back(from, to);
}

template<typename Visit>
void visitMonitors(const State& state, std::uint64_t begin, std::uint64_t end, Visit&& visit) {
    auto it = std::lower_bound(state.monitors.begin(), state.monitors.end(), begin, [](const Monitor& monitor, std::uint64_t address) { return monitor.watchEnd <= address; });
    for (; it != state.monitors.end() && it->watchBegin < end; ++it) visit(*it, std::max(begin, it->watchBegin), std::min(end, it->watchEnd));
}

void replaceStamps(State& state, const std::vector<Stamp>& fresh) {
    std::vector<Stamp> kept(fresh);
    for (const auto& stamp : state.stamps) {
        auto cursor = stamp.begin;
        for (auto it = std::lower_bound(fresh.begin(), fresh.end(), stamp.begin, [](const Stamp& entry, std::uint64_t address) { return entry.end <= address; }); it != fresh.end() && it->begin < stamp.end; ++it) {
            if (cursor < it->begin) kept.push_back({cursor, it->begin, stamp.generation});
            cursor = std::max(cursor, it->end);
        }
        if (cursor < stamp.end) kept.push_back({cursor, stamp.end, stamp.generation});
    }
    std::sort(kept.begin(), kept.end(), [](const Stamp& left, const Stamp& right) { return left.begin < right.begin; });
    state.stamps = std::move(kept);
}

void classify(State& state) {
    const auto from = thresholdBytes.load(std::memory_order_relaxed);
    if (from == 0 || GuestAllocations::GuestAllocationsGeneration_nid_postfix() == state.listed) return;
    std::uint64_t mapped = 0;
    std::uint64_t listed = 0;
    GuestAllocations::GuestAllocationsUseEntries_nid_no_patch(state.entries, listed, mapped);
    const auto& entries = state.entries;
    if (!crossed.load(std::memory_order_relaxed)) {
        std::uint64_t total = 0;
        for (const auto& entry : entries) total += entry.gpu ? entry.bytes : 0;
        if (total < from) {
            state.listed = listed;
            return;
        }
        crossed.store(true, std::memory_order_release);
    }
    std::unordered_map<std::uint64_t, std::uint64_t> known;
    std::vector<UseSpan> settled;
    std::vector<Stamp> stamps;
    std::vector<bool> touched;
    Spans written;
    const auto cellBytes = configuredCellBytes.load(std::memory_order_relaxed);
    for (std::size_t index = 0; index < entries.size(); ++index) {
        if (!unsettled(state, entries[index])) {
            if (entries[index].use == Use::Unsettled && recognized(state, entries[index])) known.emplace(entries[index].address, entries[index].serial);
            continue;
        }
        const auto first = index;
        while (index + 1 < entries.size() && unsettled(state, entries[index + 1]) && continues(entries[index], entries[index + 1])) ++index;
        const auto last = index;
        const auto begin = entries[first].address;
        const auto end = entries[last].address + entries[last].bytes;
        const auto bytes = static_cast<std::size_t>(end - begin);
        const auto used = [&] {
            for (auto at = first; at <= last; ++at) known.emplace(entries[at].address, entries[at].serial);
        };
        const auto low = (begin + BlockBytes - 1) / BlockBytes * BlockBytes;
        const auto high = end / BlockBytes * BlockBytes;
        if (low >= high || !GuestMemory::Watched(begin, bytes)) {
            used();
            continue;
        }
        guard(begin, end, true);
        const auto generation = GuestMemory::CollectWrites(begin, bytes);
        touched.assign(static_cast<std::size_t>((end - 1) / BlockBytes - begin / BlockBytes + 1), false);
        state.counts.probedBytes += bytes;
        if (generation == 0 || !probeTouched(begin, end, touched) || GuestMemory::ChangedSince(begin, bytes, generation, written) == 0) {
            guard(begin, end, false);
            used();
            continue;
        }
        for (const auto& [from, to] : written) {
            for (auto at = from / BlockBytes; at <= (to - 1) / BlockBytes; ++at) touched[static_cast<std::size_t>(at - begin / BlockBytes)] = true;
        }
        Spans unused;
        for (auto cell = cellOf(low); cell < high; cell += cellBytes) {
            const auto from = std::max(cell, begin);
            const auto to = std::min(cell + cellBytes, end);
            bool any = false;
            for (auto at = from / BlockBytes; at <= (to - 1) / BlockBytes && !any; ++at) any = touched[static_cast<std::size_t>(at - begin / BlockBytes)];
            const auto clippedFrom = std::max(from, low);
            const auto clippedTo = std::min(to, high);
            if (any || clippedFrom >= clippedTo) continue;
            if (!unused.empty() && unused.back().second == clippedFrom) unused.back().second = clippedTo;
            else unused.emplace_back(clippedFrom, clippedTo);
        }
        const bool afterUnused = first > 0 && continues(entries[first - 1], entries[first]) && entries[first - 1].use == Use::Unused;
        const bool beforeUnused = last + 1 < entries.size() && continues(entries[last], entries[last + 1]) && entries[last + 1].use == Use::Unused;
        const bool neighborBefore = first > 0 && continues(entries[first - 1], entries[first]);
        const bool neighborAfter = last + 1 < entries.size() && continues(entries[last], entries[last + 1]);
        auto reached = begin;
        bool found = false;
        std::vector<UseSpan> pieces;
        for (const auto& [from, to] : unused) {
            const bool marginBefore = from != begin || (neighborBefore && !afterUnused);
            const bool marginAfter = to != end || (neighborAfter && !beforeUnused);
            const auto coreFrom = marginBefore ? from + UnusedMemoryMarginBytes : from;
            const auto coreTo = marginAfter ? to - UnusedMemoryMarginBytes : to;
            if (coreFrom >= coreTo || coreTo - coreFrom < BlockBytes) continue;
            appendSpan(pieces, state, first, last, reached, from, Use::Used);
            appendSpan(pieces, state, first, last, from, coreFrom, Use::Margin);
            appendSpan(pieces, state, first, last, coreFrom, coreTo, Use::Unused);
            appendSpan(pieces, state, first, last, coreTo, to, Use::Margin);
            stamps.push_back({from, to, generation});
            state.counts.foundUnusedBytes += coreTo - coreFrom;
            reached = to;
            found = true;
        }
        if (!found) {
            guard(begin, end, false);
            used();
            continue;
        }
        appendSpan(pieces, state, first, last, reached, end, Use::Used);
        settled.insert(settled.end(), pieces.begin(), pieces.end());
    }
    state.known = std::move(known);
    if (!settled.empty()) GuestAllocations::GuestAllocationsSetUse_nid_no_patch(settled);
    replaceStamps(state, stamps);
    relist(state);
    Spans unwatched;
    for (const auto& monitor : state.monitors) {
        if (!GuestMemory::Watched(monitor.watchBegin, static_cast<std::size_t>(monitor.watchEnd - monitor.watchBegin))) unwatched.emplace_back(monitor.begin, monitor.end);
    }
    takeIntoUse(state, unwatched, state.counts.unwatchedBytes, nullptr);
}

void settleWritten(State& state) {
    if (state.monitors.empty()) return;
    Spans used;
    const auto written = [&](std::uint64_t begin, std::uint64_t end) {
        visitMonitors(state, begin, end, [&](const Monitor& monitor, std::uint64_t from, std::uint64_t to) { addCells(monitor, from, to, used); });
    };
#ifdef __APPLE__
    if (GuestWriteWatch::GuestWriteWatchGuardedWrites_nid_no_patch() == state.guardedWrites) return;
    std::array<std::uintptr_t, 1024> blocks;
    std::size_t count = 0;
    const bool walk = !GuestWriteWatch::GuestWriteWatchTakeGuardedWrites_nid_no_patch(&state.guardedWrites, blocks.data(), blocks.size(), &count);
    std::sort(blocks.begin(), blocks.begin() + static_cast<std::ptrdiff_t>(count));
    for (std::size_t index = 0; index < count; ++index) written(blocks[index], blocks[index] + BlockBytes);
#else
    constexpr bool walk = true;
#endif
    if (walk) {
        Spans blocksWritten;
        for (auto& stamp : state.stamps) {
            const auto generation = GuestMemory::ChangedSince(stamp.begin, static_cast<std::size_t>(stamp.end - stamp.begin), stamp.generation, blocksWritten);
            if (generation == 0) {
                written(stamp.begin, stamp.end);
                continue;
            }
            if (blocksWritten.empty()) stamp.generation = generation;
            for (const auto& [begin, end] : blocksWritten) written(begin, end);
        }
    }
    takeIntoUse(state, used, state.counts.writtenBytes, &state.counts.writtenChanges);
}

bool profiled() {
    static const bool enabled = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return enabled;
}

void noteAccess(State& state, std::uint64_t address, std::uint64_t bytes, std::uint64_t taken, const char* user) {
    constexpr std::uint64_t LargeBytes = std::uint64_t{8} << 20u;
    constexpr std::uint32_t MostLines = 64;
    if (taken < LargeBytes || state.largeAccesses >= MostLines || !profiled()) return;
    ++state.largeAccesses;
    AgcDriver::ProfilePrint_nid_no_patch("[unused-memory] 0x%llx+0x%llx took %.1f MiB into use for %s\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), static_cast<double>(taken) / 1048576.0, user);
}

void report(State& state) {
    if (!profiled()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - state.reported < std::chrono::seconds(10)) return;
    state.reported = now;
    const auto mib = [](std::uint64_t bytes) { return static_cast<double>(bytes) / 1048576.0; };
    const auto& counts = state.counts;
    AgcDriver::ProfilePrint_nid_no_patch("[unused-memory] %.1f MiB in %llu spans kept out of the imports; so far probed %.1f MiB, found unused %.1f MiB; taken into use after a write %.1f MiB (%llu times), for an access %.1f MiB (%llu times), unwatched %.1f MiB\n", mib(counts.unusedBytes),
        static_cast<unsigned long long>(counts.spans), mib(counts.probedBytes), mib(counts.foundUnusedBytes), mib(counts.writtenBytes), static_cast<unsigned long long>(counts.writtenChanges), mib(counts.accessedBytes), static_cast<unsigned long long>(counts.accessedChanges),
        mib(counts.unwatchedBytes));
}

}

void SetUnusedMemory(std::uint64_t fromBytes, std::uint64_t cellBytes) {
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    if (fromBytes == 0) {
        Spans all;
        for (const auto& monitor : state.monitors) all.emplace_back(monitor.begin, monitor.end);
        std::uint64_t bytes = 0;
        takeIntoUse(state, all, bytes, nullptr);
        crossed.store(false, std::memory_order_release);
    }
    thresholdBytes.store(fromBytes, std::memory_order_release);
    configuredCellBytes.store(cellBytes != 0 ? cellBytes : DefaultCellBytes, std::memory_order_release);
    state.listed = 0;
}

bool UnusedMemoryActive() {
    return thresholdBytes.load(std::memory_order_acquire) != 0 && crossed.load(std::memory_order_acquire);
}

bool UnusedMemorySettled() {
    if (thresholdBytes.load(std::memory_order_acquire) == 0) return true;
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    return state.listed == GuestAllocations::GuestAllocationsGeneration_nid_postfix();
}

void ClassifyUnusedMemory() {
    if (thresholdBytes.load(std::memory_order_acquire) == 0) return;
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    classify(state);
}

void SettleUnusedMemory() {
    if (thresholdBytes.load(std::memory_order_acquire) == 0) return;
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    classify(state);
    settleWritten(state);
    report(state);
}

bool OverlapsUnusedMemory(std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0 || unusedBytes.load(std::memory_order_acquire) == 0) return false;
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    bool overlaps = false;
    visitMonitors(state, address, address + bytes, [&](const Monitor&, std::uint64_t, std::uint64_t) { overlaps = true; });
    return overlaps;
}

bool TakeMemoryIntoUse(std::uint64_t address, std::uint64_t bytes, const char* user) {
    if (bytes == 0 || unusedBytes.load(std::memory_order_acquire) == 0) return false;
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    Spans used;
    visitMonitors(state, address, address + bytes, [&](const Monitor& monitor, std::uint64_t from, std::uint64_t to) { addCells(monitor, from, to, used); });
    const auto before = state.counts.accessedBytes;
    takeIntoUse(state, used, state.counts.accessedBytes, &state.counts.accessedChanges);
    noteAccess(state, address, bytes, state.counts.accessedBytes - before, user);
    return !used.empty();
}

UnusedMemoryCounts UnusedMemoryTotals() {
    auto& state = Shared();
    std::lock_guard lock(state.mutex);
    return state.counts;
}

}
