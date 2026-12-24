#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTARENALAYOUT_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTARENALAYOUT_HPP

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>

namespace GuestArena {

constexpr std::uintptr_t HostShareLimit = std::uintptr_t{16} << 30;

inline std::uintptr_t SharedArenaEnd(std::span<const std::pair<std::uintptr_t, std::uintptr_t>> reserved, std::uintptr_t base, std::uintptr_t page) {
    std::uintptr_t total = 0;
    for (const auto& [begin, end] : reserved) total += end - begin;
    auto remaining = std::max((total / page + 1) / 2 * page, total > HostShareLimit ? (total - HostShareLimit) / page * page : 0);
    for (const auto& [begin, end] : reserved) {
        if (remaining <= end - begin) return begin + remaining;
        remaining -= end - begin;
    }
    return base;
}

}

#endif
