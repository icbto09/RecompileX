#include "prx/libSceAgcDriver/Graphics/include/GpuPace.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

constexpr std::int64_t NoOverride = -1;
std::atomic<std::int64_t> slowBatchForTest{NoOverride};

std::string describe(const GpuWork& work) {
    char text[160];
    if (work.indirect) std::snprintf(text, sizeof(text), "0x%llx indirect, %zu SPIR-V words", static_cast<unsigned long long>(work.program), work.words);
    else std::snprintf(text, sizeof(text), "0x%llx %ux%ux%u, %zu SPIR-V words", static_cast<unsigned long long>(work.program), work.x, work.y, work.z, work.words);
    return text;
}

double milliseconds(GpuPace::Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

}

std::chrono::milliseconds GpuPace::SlowBatch() {
    if (const auto forced = slowBatchForTest.load(std::memory_order_relaxed); forced != NoOverride) return std::chrono::milliseconds(forced);
    static const auto configured = [] {
#ifdef __APPLE__
        constexpr long long Default = 250;
#else
        constexpr long long Default = 0;
#endif
        const char* text = std::getenv("APS5_SLOW_BATCH_MS");
        const auto parsed = text != nullptr && *text != '\0' ? std::strtoll(text, nullptr, 10) : Default;
        return std::chrono::milliseconds(std::clamp<long long>(parsed, 0, 60000));
    }();
    return configured;
}

void GpuPace::OverrideSlowBatchForTest(std::optional<std::chrono::milliseconds> slowBatch) {
    slowBatchForTest.store(slowBatch ? slowBatch->count() : NoOverride, std::memory_order_relaxed);
}

void GpuPace::Submitted(std::uint64_t serial, std::vector<GpuWork> work, std::uint32_t draws, Clock::time_point at) {
    std::lock_guard lock(mutex);
    entries.push_back({serial, std::move(work), draws, at});
}

void GpuPace::Completed(std::uint64_t serial, Clock::time_point at) {
    std::lock_guard lock(mutex);
    const auto end = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.serial > serial; });
    if (end == entries.begin()) return;
    const auto started = std::max(entries.front().submittedAt, completedAt);
    completedAt = at;
    if (at > started) settle(entries.begin(), end, at - started, at);
    entries.erase(entries.begin(), end);
}

void GpuPace::settle(std::deque<Entry>::const_iterator begin, std::deque<Entry>::const_iterator end, Clock::duration duration, Clock::time_point at) {
    const bool slow = duration >= slowBatch;
    if (!slow && programs.empty()) return;
    const bool fast = duration < slowBatch / FastShare;
    std::unordered_map<std::uint64_t, std::pair<const GpuWork*, std::uint32_t>> ran;
    std::uint32_t draws = 0;
    for (auto entry = begin; entry != end; ++entry) {
        draws += entry->draws;
        for (const auto& work : entry->work) {
            auto& [first, count] = ran[work.program];
            if (first == nullptr) first = &work;
            ++count;
        }
    }
    const bool single = ran.size() == 1 && draws == 0;
    for (const auto& [address, seen] : ran) {
        if (slow) {
            auto& program = programs[address];
            program.fast = 0;
            if (!single) continue;
            program.measured = true;
            if (program.printed != Clock::time_point{} && at - program.printed < std::chrono::seconds(10)) continue;
            program.printed = at;
            std::fprintf(stderr, "[slow-gpu] program %s: %.0f ms in %u dispatches alone in a batch\n", describe(*seen.first).c_str(), milliseconds(duration), seen.second);
        } else if (const auto found = programs.find(address); found != programs.end()) {
            found->second.fast = fast ? found->second.fast + 1 : 0;
            if (found->second.fast >= FastBatches) programs.erase(found);
        }
    }
    alone.store(programs.size(), std::memory_order_release);
}

bool GpuPace::Alone(std::uint64_t program) const {
    if (alone.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard lock(mutex);
    return programs.contains(program);
}

bool GpuPace::TakeReport(std::uint64_t program) {
    if (alone.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard lock(mutex);
    const auto found = programs.find(program);
    if (found == programs.end() || !found->second.measured || reports.size() >= ReportedPrograms) return false;
    return reports.insert(program).second;
}

std::string GpuPace::Unfinished(Clock::time_point now) const {
    constexpr std::size_t MostBatches = 4;
    constexpr std::size_t MostWork = 12;
    std::lock_guard lock(mutex);
    std::string text;
    for (std::size_t index = 0; index < std::min(entries.size(), MostBatches); ++index) {
        const auto& entry = entries[index];
        const auto started = index == 0 ? std::max(entry.submittedAt, completedAt) : entry.submittedAt;
        char line[200];
        std::snprintf(line, sizeof(line), "%s batch %llu, %s %.0f ms ago, %u draws and %zu dispatches", index == 0 ? "running:" : "; then", static_cast<unsigned long long>(entry.serial), index == 0 ? "started" : "submitted", milliseconds(now - started), entry.draws, entry.work.size());
        text += line;
        const auto first = entry.work.size() > MostWork ? entry.work.size() - MostWork : 0;
        for (auto at = first; at < entry.work.size(); ++at) text += (at == first ? " (last " : "; ") + describe(entry.work[at]);
        if (!entry.work.empty()) text += ")";
    }
    if (entries.size() > MostBatches) text += "; " + std::to_string(entries.size() - MostBatches) + " more batches";
    return text;
}

void GpuPace::ReportLost(Clock::time_point now) {
    if (lost.exchange(true, std::memory_order_acq_rel)) return;
    const auto text = Unfinished(now);
    std::fprintf(stderr, "[slow-gpu] the GPU stopped; %s\n", text.empty() ? "no batch was unfinished" : text.c_str());
    std::fflush(stderr);
}

}
