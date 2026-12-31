#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_GRAPHICSDIAGNOSTICTHRESHOLDS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_GRAPHICSDIAGNOSTICTHRESHOLDS_HPP

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace AgcDriver::GraphicsDiagnostics {

inline constexpr std::size_t MaximumPresentThresholds = 8;

struct PresentThresholds {
    std::array<std::uint64_t, MaximumPresentThresholds> values{};
    std::size_t count = 0;
};

inline bool EligibleSceneDrawSample(bool hasColorTarget, bool hasDepthTarget, std::uint64_t submission, std::uint64_t target, bool indirect, std::uint32_t indices,
                                    std::uint32_t instances, std::uint32_t indirectRecordLimit) {
    if (!hasColorTarget || !hasDepthTarget || submission == 0 || target == 0) return false;
    return indirect ? indirectRecordLimit != 0 : indices != 0 && instances != 0;
}

inline bool ParsePresentThresholds(std::string_view text, PresentThresholds& result) {
    result = {};
    if (text.empty()) return false;
    while (!text.empty()) {
        if (result.count == result.values.size()) return false;
        const auto comma = text.find(',');
        const auto token = text.substr(0, comma);
        if (token.empty()) return false;
        std::uint64_t value = 0;
        const auto parsed = std::from_chars(token.data(), token.data() + token.size(), value, 10);
        if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size()) return false;
        result.values[result.count++] = value;
        if (comma == std::string_view::npos) break;
        text.remove_prefix(comma + 1);
    }
    std::sort(result.values.begin(), result.values.begin() + static_cast<std::ptrdiff_t>(result.count));
    const auto uniqueEnd = std::unique(result.values.begin(), result.values.begin() + static_cast<std::ptrdiff_t>(result.count));
    result.count = static_cast<std::size_t>(uniqueEnd - result.values.begin());
    return result.count != 0;
}

inline bool ClaimDuePresentThreshold(const PresentThresholds& thresholds, bool repeatAtThreshold, std::uint64_t presents, std::uint64_t sampleLimit, std::size_t& nextThreshold, std::uint64_t& captured, std::uint64_t& threshold) {
    if (thresholds.count == 0 || captured >= sampleLimit) return false;
    if (repeatAtThreshold) {
        threshold = thresholds.values[0];
        if (presents < threshold) return false;
    } else {
        if (nextThreshold >= thresholds.count) return false;
        threshold = thresholds.values[nextThreshold];
        if (presents < threshold) return false;
        ++nextThreshold;
    }
    ++captured;
    return true;
}

}

#endif
