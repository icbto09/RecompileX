#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace rx::player {

struct GameOption {
    std::string name;
    std::string value;
    bool operator==(const GameOption&) const = default;
};

struct GameOptions {
    std::vector<GameOption> set;
    std::vector<std::string> refused;
};

inline std::string_view TrimmedText(std::string_view text) {
    constexpr std::string_view Blank = " \t\r\n";
    const auto first = text.find_first_not_of(Blank);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(Blank) - first + 1);
}

inline bool GameOptionNameAllowed(std::string_view name) {
    constexpr std::array<std::string_view, 4> Prefixes{"APS5_", "ANYPS5_", "MVK_CONFIG_", "RX_"};
    constexpr std::array<std::string_view, 3> Reserved{"ANYPS5_VULKAN_LIBRARY", "ANYPS5_SHADER_CACHE_DIR", "APS5_DIRECT_MEMORY_FOLDER"};
    if (name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string_view::npos) return false;
    for (const auto reserved : Reserved) {
        if (name == reserved) return false;
    }
    for (const auto prefix : Prefixes) {
        if (name.size() > prefix.size() && name.substr(0, prefix.size()) == prefix) return true;
    }
    return false;
}

inline GameOptions ParseGameOptions(std::string_view text) {
    constexpr std::string_view MadeiraPrefix = "env.";
    GameOptions options;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = TrimmedText(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (line.empty() || line.front() == '#') continue;
        const auto whole = line;
        if (const auto note = line.find(" #"); note != std::string_view::npos) line = TrimmedText(line.substr(0, note));
        const auto equals = line.find('=');
        auto name = TrimmedText(line.substr(0, equals));
        if (name.substr(0, MadeiraPrefix.size()) == MadeiraPrefix) name.remove_prefix(MadeiraPrefix.size());
        const auto value = equals == std::string_view::npos ? std::string_view{} : TrimmedText(line.substr(equals + 1));
        if (value.empty() || !GameOptionNameAllowed(name)) {
            options.refused.emplace_back(whole);
            continue;
        }
        std::erase_if(options.set, [&](const GameOption& option) { return option.name == name; });
        options.set.push_back({std::string(name), std::string(value)});
    }
    return options;
}

}
