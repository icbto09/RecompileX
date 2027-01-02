#pragma once

#include "Image.hpp"

namespace type_database {

struct Path {
    static constexpr uint32_t Most = 8;
    bool known = false;
    bool ofObject = false;
    bool real = false;
    uint64_t start = 0;
    uint32_t count = 0;
    uint32_t bytes = 0;
    uint32_t fields[Most] = {};

    bool Add(uint32_t field) {
        if (count == Most) return false;
        fields[count++] = field;
        return true;
    }

    bool Append(const Path& next) {
        if (!known || !next.known || !next.ofObject) return false;
        bytes = next.bytes;
        real = next.real;
        for (uint32_t index = 0; index < next.count; ++index)
            if (!Add(next.fields[index])) return false;
        return true;
    }
};

inline Path DecodeGetter(const Image& image, uint64_t code) {
    constexpr uint32_t MostSteps = 32;
    constexpr uint32_t Longest = 16;
    constexpr uint8_t Result = 0;
    constexpr uint8_t Object = 6;
    Path registers[16];
    Path result;
    registers[Object].known = true;
    registers[Object].ofObject = true;
    for (uint32_t step = 0; step < MostSteps; ++step) {
        if (!image.Holds(code, Longest)) return {};
        const uint8_t* at = image.At(code);
        if (at[0] == 0xc3) return result;
        if (at[0] == 0x55 || at[0] == 0x5d) {
            ++code;
            continue;
        }
        if (at[0] == 0xe9 || at[0] == 0xeb) {
            const int64_t distance = at[0] == 0xe9 ? 5 + int64_t{Load<int32_t>(at + 1)} : 2 + int64_t{Load<int8_t>(at + 1)};
            code += static_cast<uint64_t>(distance);
            continue;
        }
        uint8_t extension = 0;
        uint32_t size = 0;
        uint32_t bytes = 4;
        bool move = false;
        bool number = false;
        if (at[0] == 0xc5 && at[1] == 0xfa && at[2] == 0x10) {
            size = 3;
            number = true;
        } else {
            if ((at[0] & 0xf0) == 0x40) extension = at[size++];
            if ((extension & 8) != 0) bytes = 8;
            if (at[size] == 0x8b) {
                ++size;
            } else if (at[size] == 0x89) {
                ++size;
                move = true;
            } else if (at[size] == 0x8a) {
                ++size;
                bytes = 1;
            } else if (at[size] == 0x0f && at[size + 1] == 0xb6) {
                size += 2;
                bytes = 1;
            } else {
                return {};
            }
        }
        const uint8_t form = at[size++];
        const uint8_t mode = form >> 6;
        const auto left = static_cast<uint8_t>((form >> 3 & 7) | ((extension & 4) != 0 ? 8 : 0));
        const auto right = static_cast<uint8_t>((form & 7) | ((extension & 1) != 0 ? 8 : 0));
        if (move) {
            if (mode != 3) return {};
            registers[right] = registers[left];
            code += size;
            continue;
        }
        if (mode == 3) {
            if (number) return {};
            registers[left] = registers[right];
            code += size;
            continue;
        }
        Path loaded;
        if (mode == 0 && (form & 7) == 5) {
            loaded.start = code + size + 4 + static_cast<uint64_t>(int64_t{Load<int32_t>(at + size)});
            loaded.known = image.Holds(loaded.start, 8);
            size += 4;
        } else {
            if ((form & 7) == 4) return {};
            loaded = registers[right];
            const uint32_t field = mode == 0 ? 0 : mode == 1 ? static_cast<uint32_t>(int32_t{Load<int8_t>(at + size)}) : Load<uint32_t>(at + size);
            size += mode == 0 ? 0 : mode == 1 ? 1 : 4;
            if (!loaded.Add(field)) return {};
        }
        loaded.bytes = bytes;
        loaded.real = number;
        if (!number) registers[left] = loaded;
        if (left == Result) result = loaded;
        code += size;
    }
    return {};
}

template <class Host>
uint64_t Resolve(const Image& image, const Path& path, uint64_t object = 0) {
    if (!path.known || path.ofObject != (object != 0) || (path.ofObject && path.count == 0)) return 0;
    uint64_t address = path.ofObject ? object + path.fields[0] : reinterpret_cast<uint64_t>(image.base) + path.start;
    for (uint32_t index = path.ofObject ? 1 : 0; index < path.count; ++index) {
        uint64_t pointer = 0;
        if (!Host::Read(address, &pointer, sizeof(pointer)) || pointer < 0x10000) return 0;
        address = pointer + path.fields[index];
    }
    return address;
}

}
