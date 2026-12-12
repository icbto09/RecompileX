#ifndef CORE_RECOMPILER_INCLUDE_RX_CPU_HPP
#define CORE_RECOMPILER_INCLUDE_RX_CPU_HPP

#include <array>
#include <cstdint>

namespace rx {

std::array<std::uint32_t, 4> GuestCpuid(std::uint32_t leaf, std::uint32_t subleaf);
std::uint64_t GuestXgetbv(std::uint32_t index);
std::uint64_t GuestReadTsc();

}

#endif
