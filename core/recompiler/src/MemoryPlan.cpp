#include "MemoryPlan.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <set>
#include <sstream>
#include <stdexcept>

namespace rx {

namespace {

[[noreturn]] void Reject(std::size_t line, std::string_view reason) {
    throw std::runtime_error(std::format("memory plan line {}: {}", line, reason));
}

std::uint64_t Number(const std::string& word, std::size_t line) {
    std::uint64_t value = 0;
    if (!word.starts_with("0x")) Reject(line, "numbers are written in hexadecimal with 0x");
    const char* const end = word.data() + word.size();
    const auto parsed = std::from_chars(word.data() + 2, end, value, 16);
    if (parsed.ec != std::errc() || parsed.ptr != end) Reject(line, "\"" + word + "\" is not a 64-bit number");
    return value;
}

std::uint64_t LittleEndian(std::span<const std::uint8_t> bytes) {
    std::uint64_t value = 0;
    for (std::size_t index = bytes.size(); index > 0; --index) value = value << 8 | bytes[index - 1];
    return value;
}

}

MemoryPlan ParseMemoryPlan(std::string_view text) {
    MemoryPlan plan;
    std::istringstream lines{std::string(text)};
    std::string content;
    for (std::size_t line = 1; std::getline(lines, content); ++line) {
        std::istringstream fields(content);
        std::vector<std::string> words;
        for (std::string word; fields >> word;) words.push_back(word);
        if (words.empty()) continue;
        if (words.front() == "title") {
            if (words.size() != 2 || !plan.title.empty()) Reject(line, "one title with one title ID is needed");
            plan.title = words[1];
            continue;
        }
        if (words.size() != 3) Reject(line, "an instruction address, the value it loads and the new value are needed");
        const auto address = Number(words[0], line);
        const ConstantChange change{Number(words[1], line), Number(words[2], line)};
        if (std::format("{:x}", change.replacement).size() > std::format("{:x}", change.expected).size())
            Reject(line, "the new value has more digits than the old one, which would move code between source files");
        if (!plan.changes.emplace(address, change).second) Reject(line, "the address is listed twice");
    }
    if (plan.title.empty()) throw std::runtime_error("memory plan has no title");
    if (plan.changes.empty()) throw std::runtime_error("memory plan changes nothing");
    return plan;
}

std::string MemoryPlanMismatch(const ElfImage& image, const ConstantChanges& changes) {
    constexpr std::size_t MoveBytes = 10;
    for (const auto& [address, change] : changes) {
        const auto bytes = image.Bytes(address, MoveBytes);
        const bool move = image.IsExecutable(address) && bytes.size() == MoveBytes && (bytes[0] & 0xfe) == 0x48 && (bytes[1] & 0xf8) == 0xb8;
        if (!move) return std::format("{:#x} is not a 64-bit constant load", address);
        const auto value = LittleEndian(bytes.subspan(2));
        if (value != change.expected) return std::format("{:#x} loads {:#x}, not {:#x}", address, value, change.expected);
    }
    return {};
}

void RequireAppliedChanges(const ConstantChanges& changes, const std::vector<std::uint64_t>& applied) {
    const std::set<std::uint64_t> done(applied.begin(), applied.end());
    for (const auto& [address, change] : changes)
        if (!done.contains(address)) throw std::runtime_error(std::format("memory plan: the instruction at {:#x} was not translated", address));
}

}
