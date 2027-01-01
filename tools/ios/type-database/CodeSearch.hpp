#pragma once

#include "Objects.hpp"

namespace type_database {

template <class Host>
class CodeSearch {
public:
    CodeSearch(const Image& image, Reader<Host>& reader) : image_(image), reader_(reader), written_(MostFunctions) {}

    void Around(const char* typeName) {
        constexpr uint32_t Before = 0x400;
        constexpr uint32_t After = 0x800;
        const Tables& tables = reader_.Database();
        const uint32_t type = reader_.TypeNamed(typeName);
        for (uint32_t method = 1; type != 0 && method < tables.methodCount; ++method) {
            if (tables.MethodType(method) != type) continue;
            const uint64_t code = reader_.CodeOf(method);
            const uint64_t target = code == 0 ? 0 : FirstTarget(code);
            if (target == 0) continue;
            Keep(target);
            for (uint64_t at = target > image_.low + Before ? target - Before : image_.low; at < target + After; at += 16)
                if (reader_.IsFunction(at)) Keep(at);
        }
        Report("functions around the type", typeName);
    }

    void Uses(uint64_t global) {
        for (uint64_t at = image_.low + 3; at + 8 < image_.high; ++at) {
            if ((image_.At(at)[-1] & 0xc7) != 0x05) continue;
            const uint64_t target = at + 4 + static_cast<uint64_t>(int64_t{Load<int32_t>(image_.At(at))});
            if (target == global) Note(at);
        }
        Report("functions that use a global", nullptr);
    }

    void Numbers(uint32_t field) {
        for (uint64_t at = image_.low + 4; at + 8 < image_.high; ++at) {
            if (Load<uint32_t>(image_.At(at)) != field || (image_.At(at)[-1] >> 6) != 2 || image_.At(at)[-4] != 0xc5) continue;
            Note(at);
        }
        Report("functions that read or write a number", nullptr);
    }

    void Callers() {
        constexpr uint32_t Popular = 24;
        constexpr uint32_t Slots = 1u << 14;
        Map<Host> targets(Slots);
        typename Array<Host>::template Of<uint32_t> counts;
        const uint32_t before = functions_.size;
        for (uint32_t index = 0; index < before; ++index) {
            counts.Add(0, MostFunctions);
            if (reader_.MethodAt(functions_.items[index]) == 0xffffffff) targets.Add(functions_.items[index], index + 1);
        }
        if (counts.size != before || targets.room == 0) return;
        const auto each = [&](const auto& act) {
            for (uint64_t at = image_.low; at + 8 < image_.high; ++at) {
                const uint8_t byte = *image_.At(at);
                if (byte != 0xe8 && byte != 0xe9) continue;
                const uint64_t target = at + 5 + static_cast<uint64_t>(int64_t{Load<int32_t>(image_.At(at + 1))});
                if (!image_.Holds(target, 16) || target % 16 != 0) continue;
                if (const uint32_t place = targets.Find(target); place != 0) act(at, place - 1);
            }
        };
        each([&](uint64_t, uint32_t place) { ++counts.items[place]; });
        each([&](uint64_t at, uint32_t place) {
            if (counts.items[place] <= Popular) Note(at);
        });
        Report("functions with their callers", nullptr);
    }

    void Write() {
        constexpr uint32_t Budget = 2u << 20;
        uint32_t bytes = 0;
        for (uint32_t index = 0; index < functions_.size && bytes < Budget; ++index) bytes += reader_.WriteCode(functions_.items[index], Largest);
        typename Host::Out line;
        line.Text("code bytes").Decimal(bytes).Write();
        for (uint32_t index = 0; index < far_.size; ++index) {
            const uint64_t from = far_.items[index] - Window / 2;
            if (image_.Holds(from, Window)) line.Text("code inside").Hex(from).Text(" ").Bytes(image_.At(from), Window).Write();
        }
    }

private:
    static constexpr uint32_t MostFunctions = 3000;
    static constexpr uint32_t MostFar = 400;
    static constexpr uint32_t Largest = 16384;
    static constexpr uint32_t Window = 640;

    Image image_;
    Reader<Host>& reader_;
    Set<Host> written_;
    typename Array<Host>::template Of<uint64_t> functions_;
    typename Array<Host>::template Of<uint64_t> far_;

    void Note(uint64_t at) {
        const uint64_t start = Start(at);
        Keep(start);
        if (start == 0 || at - start > Largest - Window) far_.Add(at, MostFar);
    }

    void Keep(uint64_t function) {
        if (function == 0 || !image_.Holds(function, 16) || written_.Has(static_cast<uint32_t>(function))) return;
        if (functions_.Add(function, MostFunctions)) written_.Add(static_cast<uint32_t>(function));
    }

    uint64_t Start(uint64_t at) const {
        constexpr uint64_t Farthest = 65536;
        uint64_t start = at / 16 * 16;
        while (at - start < Farthest && start > image_.low && !reader_.IsFunction(start)) start -= 16;
        return reader_.IsFunction(start) ? start : 0;
    }

    uint64_t FirstTarget(uint64_t code) const {
        constexpr uint32_t Size = 32;
        for (uint32_t at = 0; at + 5 <= Size && image_.Holds(code + at, 8); ++at) {
            const uint8_t byte = image_.At(code)[at];
            if (byte != 0xe8 && byte != 0xe9) continue;
            const uint64_t target = code + at + 5 + static_cast<uint64_t>(int64_t{Load<int32_t>(image_.At(code + at + 1))});
            return reader_.IsFunction(target) ? target : 0;
        }
        return 0;
    }

    void Report(const char* what, const char* name) const {
        typename Host::Out line;
        line.Text(what).Text(" ").Text(name == nullptr ? "" : name).Text(" so far").Decimal(functions_.size).Write();
    }
};

}
