#pragma once

#include "Rebind.hpp"

namespace stop_report {

struct Library {
    const uint8_t* symbols = nullptr;
    const uint8_t* strings = nullptr;
    const char* text = nullptr;
    uint64_t textBytes = 0;
    uint32_t symbolCount = 0;
};

template <typename Visit>
Library InspectLibrary(const uint8_t* header, Visit&& dependency) {
    constexpr uint32_t SymbolCommand = 0x2;
    constexpr uint32_t LoadCommand = 0xc;
    constexpr uint32_t SegmentCommand = 0x19;
    constexpr uint32_t WeakLoadCommand = 0x80000018;
    constexpr uint32_t ReexportCommand = 0x8000001f;
    Library library;
    uint64_t slide = 0;
    uint64_t linkedit = 0;
    bool hasLinkedit = false;
    const uint8_t* symbols = nullptr;
    const uint8_t* command = header + 32;
    uint32_t ordinal = 0;
    for (uint32_t index = 0; index < Value<uint32_t>(header + 16); ++index, command += Value<uint32_t>(command + 4)) {
        const uint32_t kind = Value<uint32_t>(command);
        if (kind == SymbolCommand) symbols = command;
        if (kind == LoadCommand || kind == WeakLoadCommand || kind == ReexportCommand)
            dependency(++ordinal, reinterpret_cast<const char*>(command + Value<uint32_t>(command + 8)));
        if (kind != SegmentCommand) continue;
        const char* name = reinterpret_cast<const char*>(command + 8);
        if (Same(name, "__LINKEDIT", 16)) {
            linkedit = Value<uint64_t>(command + 24) - Value<uint64_t>(command + 40);
            hasLinkedit = true;
        }
        if (!Same(name, "__TEXT", 16)) continue;
        slide = reinterpret_cast<uint64_t>(header) - Value<uint64_t>(command + 24);
        for (uint32_t at = 0; at < Value<uint32_t>(command + 64); ++at) {
            const uint8_t* section = command + 72 + at * 80;
            if (!Same(reinterpret_cast<const char*>(section), "__cstring", 16)) continue;
            library.text = reinterpret_cast<const char*>(slide + Value<uint64_t>(section + 32));
            library.textBytes = Value<uint64_t>(section + 40);
        }
    }
    if (symbols == nullptr || !hasLinkedit) return library;
    const auto* file = reinterpret_cast<const uint8_t*>(slide + linkedit);
    library.symbols = file + Value<uint32_t>(symbols + 8);
    library.symbolCount = Value<uint32_t>(symbols + 12);
    library.strings = file + Value<uint32_t>(symbols + 16);
    return library;
}

template <typename Visit>
void EachImport(const Library& library, Visit&& visit) {
    constexpr uint8_t DebugMask = 0xe0;
    constexpr uint8_t TypeMask = 0x0e;
    for (uint32_t index = 0; index < library.symbolCount; ++index) {
        const uint8_t* symbol = library.symbols + index * 16;
        if ((symbol[4] & (DebugMask | TypeMask)) != 0 || (symbol[4] & 1) == 0 || Value<uint64_t>(symbol + 8) != 0) continue;
        visit(static_cast<uint32_t>(Value<uint16_t>(symbol + 6) >> 8), reinterpret_cast<const char*>(library.strings + Value<uint32_t>(symbol)));
    }
}

template <typename Visit>
void EachText(const Library& library, Visit&& visit) {
    for (uint64_t at = 0; at < library.textBytes;) {
        uint64_t end = at;
        while (end < library.textBytes && library.text[end] != 0) ++end;
        if (end > at) visit(library.text + at, end - at);
        at = end + 1;
    }
}

}
