#pragma once

#include "Rebind.hpp"

#include <sys/mman.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

inline std::uint8_t* LoadTestImage(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    const std::vector<char> file{std::istreambuf_iterator<char>(stream), {}};
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(file.data());
    const auto segments = [&](auto&& visit) {
        const std::uint8_t* command = bytes + 32;
        for (std::uint32_t index = 0; index < stop_report::Value<std::uint32_t>(bytes + 16); ++index, command += stop_report::Value<std::uint32_t>(command + 4))
            if (stop_report::Value<std::uint32_t>(command) == 0x19) visit(command);
    };
    std::uint64_t end = 0;
    segments([&](const std::uint8_t* command) { end = std::max(end, stop_report::Value<std::uint64_t>(command + 24) + stop_report::Value<std::uint64_t>(command + 32)); });
    auto* image = static_cast<std::uint8_t*>(mmap(nullptr, end, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    if (image == MAP_FAILED) return nullptr;
    segments([&](const std::uint8_t* command) {
        std::memcpy(image + stop_report::Value<std::uint64_t>(command + 24), bytes + stop_report::Value<std::uint64_t>(command + 40), stop_report::Value<std::uint64_t>(command + 48));
    });
    return image;
}
