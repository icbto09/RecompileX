#pragma once

#include "TypeDatabase.hpp"

namespace type_database {

template <class Host>
class Commands {
public:
    explicit Commands(const Image& image) : image_(image) {}

    void Run(const char* text) {
        while (*text != 0) {
            count_ = 0;
            while (*text != 0 && *text != ';') {
                while (*text == ' ') ++text;
                size_t size = 0;
                while (*text != 0 && *text != ';' && *text != ' ') {
                    if (size < sizeof(tokens_[0]) - 1 && count_ < Most) tokens_[count_][size++] = *text;
                    ++text;
                }
                if (size != 0) tokens_[count_++][size] = 0;
            }
            if (*text == ';') ++text;
            if (count_ != 0) Do();
        }
    }

private:
    using Out = typename Host::Out;
    static constexpr int Most = 24;

    Image image_;
    char tokens_[Most + 1][64];
    int count_ = 0;

    static bool Number(const char* text, uint64_t& value) {
        unsigned base = 10;
        if (text[0] == '0' && text[1] == 'x') base = 16, text += 2;
        if (*text == 0) return false;
        for (value = 0; *text != 0; ++text) {
            const unsigned digit = *text >= 'a' ? static_cast<unsigned>(*text - 'a') + 10 : *text >= '0' && *text <= '9' ? static_cast<unsigned>(*text - '0') : 99;
            if (digit >= base) return false;
            value = value * base + digit;
        }
        return true;
    }

    void Refuse() const {
        Out line;
        line.Text("not understood:");
        for (int index = 0; index < count_; ++index) line.Text(" ").Text(tokens_[index]);
        line.Write();
    }

    bool Resolve(const char* stop, uint64_t& address, int& next) const {
        uint64_t value = 0;
        if (count_ < 2 || !Number(tokens_[1], value)) return false;
        address = reinterpret_cast<uint64_t>(image_.base) + value;
        for (next = 2; next < count_ && !Same(tokens_[next], stop); ++next) {
            uint64_t pointer = 0;
            if (!Number(tokens_[next], value) || !Host::Read(address, &pointer, sizeof(pointer))) return false;
            address = pointer + value;
        }
        ++next;
        return true;
    }

    void Dump(uint64_t address, uint64_t size) const {
        constexpr uint64_t Row = 64;
        constexpr uint64_t Largest = 16384;
        Out line;
        for (uint64_t at = 0; at < size && at < Largest; at += Row) {
            uint8_t bytes[Row];
            const uint64_t part = size - at < Row ? size - at : Row;
            if (!Host::Read(address + at, bytes, part)) {
                line.Text("unreadable").Hex(address + at).Write();
                return;
            }
            line.Text("memory").Hex(address + at);
            if (image_.Holds(image_.Offset(address + at), 1)) line.Text(" image").Hex(image_.Offset(address + at));
            line.Text(" ").Bytes(bytes, static_cast<uint32_t>(part)).Write();
        }
    }

    void Uses(uint64_t wanted) const {
        constexpr int MostUses = 400;
        Out line;
        int found = 0;
        for (uint64_t at = image_.low; at + 8 < image_.high && found < MostUses; ++at) {
            const uint64_t target = at + 4 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(image_.At(at))));
            const bool pointer = at % 8 == 0 && image_.Offset(Load<uint64_t>(image_.At(at))) == wanted;
            if (target != wanted && !pointer) continue;
            ++found;
            const uint64_t from = at - image_.low < 96 ? image_.low : at - 96;
            const uint64_t size = image_.high - from < 256 ? image_.high - from : 256;
            line.Text(pointer ? "pointer" : "use").Hex(at).Text(" of").Hex(wanted).Text(" from").Hex(from).Text(" ").Bytes(image_.At(from), static_cast<uint32_t>(size)).Write();
        }
        line.Text("uses of").Hex(wanted).Text(" found").Decimal(static_cast<uint64_t>(found)).Write();
    }

    void Look(bool words) {
        const char* given[Most + 1];
        const char* none[] = {nullptr};
        for (int index = 1; index < count_; ++index) given[index - 1] = tokens_[index];
        given[count_ - 1] = nullptr;
        auto* const memory = Host::Allocate(sizeof(Reader<Host>));
        if (memory == nullptr) return;
        auto* const reader = new (memory) Reader<Host>(image_, words ? given : none, words ? none : given);
        reader->Run();
        reader->~Reader<Host>();
        Host::Release(memory);
    }

    void Set(bool keep) const {
        constexpr int Interval = 100;
        uint64_t address = 0;
        uint64_t value = 0;
        int next = 0;
        if (!Resolve("=", address, next) || next >= count_ || !Number(tokens_[next], value)) return Refuse();
        const auto word = static_cast<uint32_t>(value);
        uint32_t before = 0;
        Out line;
        if (!Host::Read(address, &before, sizeof(before)) || !Host::Store(address, &word, sizeof(word))) {
            line.Text("cannot set").Hex(address).Write();
            return;
        }
        line.Text("set").Hex(address).Text(" from").Hex(before).Text(" to").Hex(word).Write();
        uint32_t corrections = 0;
        while (keep && Host::Wait(Interval)) {
            uint64_t again = 0;
            uint32_t now = 0;
            if (!Resolve("=", again, next) || !Host::Read(again, &now, sizeof(now)) || now == word) continue;
            Host::Store(again, &word, sizeof(word));
            if (++corrections <= 20) line.Text("set again").Hex(again).Text(" from").Hex(now).Write();
        }
    }

    void Do() {
        uint64_t address = 0;
        uint64_t size = 256;
        int next = 0;
        const char* const name = tokens_[0];
        if (Same(name, "after") && count_ == 2 && Number(tokens_[1], size)) {
            for (uint64_t second = 0; second < size; ++second) Host::Wait(1000);
        } else if (Same(name, "show")) {
            if (!Resolve(":", address, next) || (next < count_ && !Number(tokens_[next], size))) return Refuse();
            Dump(address, size);
        } else if (Same(name, "uses") && count_ == 2 && Number(tokens_[1], address)) {
            Uses(address);
        } else if ((Same(name, "words") || Same(name, "types")) && count_ >= 2) {
            Look(Same(name, "words"));
        } else if (Same(name, "set") || Same(name, "keep")) {
            Set(Same(name, "keep"));
        } else {
            Refuse();
        }
    }
};

}
