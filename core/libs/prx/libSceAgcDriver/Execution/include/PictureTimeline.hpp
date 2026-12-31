#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PICTURETIMELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PICTURETIMELINE_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

class PictureTimeline {
public:
    using Clock = std::chrono::steady_clock;

    enum class Track : std::uint8_t { Other, Packets, Commits, Compute, Display, Count };
    enum class Cause : std::uint8_t { QueuedWork, GpuResults, Label, Lock, NoWork, LongItem, Count };

    static constexpr std::array<const char*, static_cast<std::size_t>(Track::Count)> TrackNames{"other", "packets", "commits", "compute", "display"};
    static constexpr std::array<const char*, static_cast<std::size_t>(Cause::Count)> CauseNames{"queued work", "GPU results", "label", "lock", "no work", "long item"};
    static constexpr std::size_t MostEvents = 4096;
    static constexpr std::size_t MostWriters = 8192;
    static constexpr std::size_t MostLines = 40;
    static constexpr auto ShortestEvent = std::chrono::microseconds(100);

    explicit PictureTimeline(Clock::duration every) : every(every) {}

    static PictureTimeline& Get() {
        static PictureTimeline timeline(std::chrono::seconds(10));
        return timeline;
    }

    static void Bind(Track track) { boundTrack() = track; }
    static void Program(std::uint64_t address) { currentProgram() = address; }
    static std::uint64_t Program() { return currentProgram(); }

    bool Sampling() const { return sampling.load(std::memory_order_relaxed); }

    void Wrote(const char* kind, std::uint64_t begin, std::uint64_t end) {
        if (!Sampling()) return;
        std::lock_guard lock(mutex);
        if (writers.size() < MostWriters) writers.push_back({kind, currentProgram(), begin, end, Clock::now()});
    }

    void Add(Cause cause, const char* what, std::uint64_t address, std::uint64_t bytes, Clock::time_point begin, Clock::time_point end) {
        if (!Sampling() || end - begin < ShortestEvent) return;
        std::lock_guard lock(mutex);
        if (events.size() == MostEvents) {
            ++lost;
            return;
        }
        events.push_back({boundTrack(), cause, what, currentProgram(), address, bytes, begin, end, writerOf(address, bytes)});
    }

    std::vector<std::string> Picture(std::uint64_t present, Clock::time_point now) {
        std::lock_guard lock(mutex);
        std::vector<std::string> lines;
        if (Sampling()) {
            sampling.store(false, std::memory_order_relaxed);
            lines = report(present, now);
            events.clear();
            writers.clear();
            lost = 0;
            next = now + every;
        } else if (now >= next) {
            started = now;
            sampling.store(true, std::memory_order_relaxed);
        }
        return lines;
    }

private:
    struct Writer {
        const char* kind = nullptr;
        std::uint64_t program = 0;
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        Clock::time_point at{};
    };

    struct Event {
        Track track = Track::Other;
        Cause cause = Cause::QueuedWork;
        const char* what = nullptr;
        std::uint64_t program = 0;
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        Clock::time_point begin{};
        Clock::time_point end{};
        Writer writer;
    };

    static Track& boundTrack() {
        static thread_local Track track = Track::Other;
        return track;
    }

    static std::uint64_t& currentProgram() {
        static thread_local std::uint64_t program = 0;
        return program;
    }

    static double milliseconds(Clock::duration elapsed) {
        return std::chrono::duration<double, std::milli>(elapsed).count();
    }

    Writer writerOf(std::uint64_t address, std::uint64_t bytes) const {
        if (address == 0 || bytes == 0) return {};
        const auto found = std::find_if(writers.rbegin(), writers.rend(), [&](const Writer& writer) { return address < writer.end && writer.begin < address + bytes; });
        return found != writers.rend() ? *found : Writer{};
    }

    static Clock::duration covered(std::vector<std::pair<Clock::time_point, Clock::time_point>>& spans) {
        std::ranges::sort(spans);
        Clock::duration total{};
        Clock::time_point reached{};
        for (const auto& [begin, end] : spans) {
            if (end <= reached) continue;
            total += end - std::max(begin, reached);
            reached = end;
        }
        return total;
    }

    std::vector<std::string> report(std::uint64_t present, Clock::time_point now) const {
        std::vector<std::string> lines;
        const auto length = now - started;
        std::string summary = "[picture] before present " + std::to_string(present) + ": " + text("%.1f ms", milliseconds(length));
        for (const auto track : {Track::Packets, Track::Commits, Track::Compute}) {
            std::array<Clock::duration, static_cast<std::size_t>(Cause::Count)> waited{};
            std::vector<std::pair<Clock::time_point, Clock::time_point>> waits;
            for (const auto& event : events) {
                if (event.track != track || event.cause == Cause::LongItem) continue;
                const std::pair inside{std::max(event.begin, started), std::min(event.end, now)};
                if (inside.second <= inside.first) continue;
                waited[static_cast<std::size_t>(event.cause)] += inside.second - inside.first;
                waits.push_back(inside);
            }
            summary += std::string("; ") + TrackNames[static_cast<std::size_t>(track)];
            if (track != Track::Compute) summary += text(" worked %.1f", milliseconds(length - covered(waits)));
            summary += " waited";
            for (std::size_t cause = 0; cause < waited.size(); ++cause) {
                if (waited[cause] != Clock::duration::zero()) summary += std::string(" ") + CauseNames[cause] + text(" %.1f", milliseconds(waited[cause]));
            }
        }
        if (lost != 0) summary += "; " + std::to_string(lost) + " events not kept";
        lines.push_back(std::move(summary));
        std::vector<const Event*> longest;
        for (const auto& event : events) {
            if (event.end > started && event.begin < now) longest.push_back(&event);
        }
        std::ranges::sort(longest, [](const Event* left, const Event* right) { return left->end - left->begin > right->end - right->begin; });
        if (longest.size() > MostLines) longest.resize(MostLines);
        std::ranges::sort(longest, [](const Event* left, const Event* right) { return left->begin < right->begin; });
        for (const auto* event : longest) lines.push_back(line(*event));
        return lines;
    }

    std::string line(const Event& event) const {
        std::string result = "[picture]" + text(" %+.1f ms", milliseconds(event.begin - started)) + text(" %.1f ms ", milliseconds(event.end - event.begin))
            + TrackNames[static_cast<std::size_t>(event.track)] + ": " + CauseNames[static_cast<std::size_t>(event.cause)];
        if (event.what != nullptr) result += std::string(", ") + event.what;
        if (event.program != 0) result += " program " + hexadecimal(event.program);
        if (event.address != 0) result += " at " + hexadecimal(event.address) + "+" + hexadecimal(event.bytes);
        if (event.address == 0) return result;
        if (event.writer.kind == nullptr) return result + ", writer not in this picture's queue";
        return result + ", written by " + event.writer.kind + " program " + hexadecimal(event.writer.program) + " range " + hexadecimal(event.writer.end - event.writer.begin) + text(" queued %.1f ms before", milliseconds(event.begin - event.writer.at));
    }

    static std::string text(const char* format, double value) {
        std::array<char, 64> buffer{};
        std::snprintf(buffer.data(), buffer.size(), format, value);
        return buffer.data();
    }

    static std::string hexadecimal(std::uint64_t value) {
        std::array<char, 24> buffer{};
        std::snprintf(buffer.data(), buffer.size(), "0x%llx", static_cast<unsigned long long>(value));
        return buffer.data();
    }

    std::mutex mutex;
    std::atomic<bool> sampling{false};
    const Clock::duration every;
    Clock::time_point started{};
    Clock::time_point next{};
    std::vector<Event> events;
    std::vector<Writer> writers;
    std::uint64_t lost = 0;
};

}

#endif
