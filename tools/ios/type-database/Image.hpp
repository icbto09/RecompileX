#pragma once

#include <stddef.h>
#include <stdint.h>

namespace type_database {

struct Image {
    const uint8_t* base;
    uint64_t low;
    uint64_t high;

    bool Holds(uint64_t offset, uint64_t size) const { return offset >= low && offset < high && high - offset >= size; }
    const uint8_t* At(uint64_t offset) const { return base + offset; }
    uint64_t Offset(uint64_t address) const { return address - reinterpret_cast<uint64_t>(base); }
};

template <class T>
T Load(const uint8_t* at) {
    T value;
    __builtin_memcpy(&value, at, sizeof(value));
    return value;
}

}
