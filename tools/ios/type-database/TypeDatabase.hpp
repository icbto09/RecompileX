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

inline size_t Length(const char* text) {
    size_t size = 0;
    while (text[size] != 0) ++size;
    return size;
}

inline bool Same(const char* left, const char* right) {
    while (*left != 0 && *left == *right) ++left, ++right;
    return *left == *right;
}

inline bool Starts(const char* text, const char* start) {
    while (*start != 0)
        if (*text++ != *start++) return false;
    return true;
}

inline bool Contains(const char* text, const char* part) {
    for (; *text != 0; ++text)
        if (*text == *part && Starts(text, part)) return true;
    return false;
}

inline bool ContainsAny(const char* text, const char* const* parts) {
    for (; *parts != nullptr; ++parts)
        if (Contains(text, *parts)) return true;
    return false;
}

inline uint32_t BitsFor(uint32_t count) {
    uint32_t bits = 1;
    while (bits < 32 && (uint64_t{1} << bits) < count) ++bits;
    return bits;
}

template <class Host>
struct Array {
    template <class T>
    struct Of {
        T* items = nullptr;
        uint32_t size = 0;
        uint32_t room = 0;

        ~Of() { Host::Release(items); }

        bool Add(const T& value, uint32_t limit) {
            if (size == limit) return false;
            if (size == room) {
                const uint32_t larger = room == 0 ? 256 : room * 2;
                auto* const moved = static_cast<T*>(Host::Allocate(sizeof(T) * larger));
                if (moved == nullptr) return false;
                if (size != 0) __builtin_memcpy(static_cast<void*>(moved), items, sizeof(T) * size);
                Host::Release(items);
                items = moved;
                room = larger;
            }
            items[size++] = value;
            return true;
        }
    };
};

template <class Host>
struct Set {
    static constexpr uint32_t Empty = 0xffffffff;
    uint32_t* slots = nullptr;
    uint32_t mask = 0;
    uint32_t size = 0;

    explicit Set(uint32_t expected) {
        uint32_t room = 1024;
        while (room < expected * 4) room *= 2;
        slots = static_cast<uint32_t*>(Host::Allocate(sizeof(uint32_t) * room));
        if (slots == nullptr) return;
        mask = room - 1;
        for (uint32_t index = 0; index < room; ++index) slots[index] = Empty;
    }
    ~Set() { Host::Release(slots); }

    static uint32_t Hash(uint32_t value) { return (value * 0x9e3779b1u) >> 7; }

    void Add(uint32_t value) {
        if (slots == nullptr || value == Empty) return;
        uint32_t at = Hash(value) & mask;
        while (slots[at] != Empty && slots[at] != value) at = (at + 1) & mask;
        if (slots[at] == value) return;
        slots[at] = value;
        ++size;
    }

    bool Has(uint32_t value) const {
        if (slots == nullptr || value == Empty) return false;
        uint32_t at = Hash(value) & mask;
        while (slots[at] != Empty) {
            if (slots[at] == value) return true;
            at = (at + 1) & mask;
        }
        return false;
    }
};

struct Region {
    uint64_t begin = 0;
    uint64_t end = 0;
    uint32_t header = 0;
    uint32_t count = 0;
    uint32_t stride = 0;
    uint32_t texts = 0;
    uint32_t text[4] = {};
};

struct BitField {
    uint32_t word = 0;
    uint32_t shift = 0;
    uint32_t bits = 0;
    bool found = false;

    uint32_t Read(const uint8_t* record) const { return static_cast<uint32_t>(Load<uint64_t>(record + word) >> shift) & static_cast<uint32_t>((uint64_t{1} << bits) - 1); }
};

enum class Base { Image, Record, Database, Pointer, None };

inline const char* BaseName(Base base) {
    switch (base) {
        case Base::Image: return "image";
        case Base::Record: return "record";
        case Base::Database: return "database";
        case Base::Pointer: return "pointer";
        case Base::None: break;
    }
    return "none";
}

struct Code {
    Base base = Base::None;
    uint32_t field = 0;
};

template <class Host>
class Reader {
public:
    Reader(const Image& image, const char* const* words, const char* const* types) : image_(image), words_(words), types_(types) {}

    void Run() {
        Collect();
        Out line;
        line.Text("image low").Hex(image_.low).Text(" high").Hex(image_.high).Text(" names").Decimal(names_.size).Text(" databases").Decimal(databases_.size).Write();
        for (uint32_t index = 0; index < databases_.size; ++index) Database(databases_.items[index]);
        Outside();
        line.Text("done, lines").Decimal(Out::Written()).Write();
    }

private:
    using Out = typename Host::Out;
    template <class T>
    using List = typename Array<Host>::template Of<T>;

    static constexpr uint32_t Magic = 0x00424454;
    static constexpr uint32_t MostNames = 20000;
    static constexpr uint32_t MostRegions = 40;
    static constexpr uint32_t HeaderBytes = 0x180;
    static constexpr uint64_t LastRegionBytes = uint64_t{1} << 27;

    struct Name {
        uint32_t offset;
    };

    struct Method {
        uint32_t record;
        uint32_t name;
        uint32_t type;
        uint32_t code;
    };

    Image image_;
    const char* const* words_;
    const char* const* types_;
    List<Name> names_;
    List<uint32_t> databases_;
    Region regions_[MostRegions];
    uint32_t regionCount_ = 0;
    uint32_t strings_ = 0;
    uint64_t database_ = 0;

    const char* Text(uint64_t offset) const { return reinterpret_cast<const char*>(image_.At(offset)); }

    void Collect() {
        uint64_t start = image_.low;
        for (uint64_t at = image_.low; at < image_.high; ++at) {
            const uint8_t byte = *image_.At(at);
            if (at % 4 == 0 && byte == 'T' && image_.Holds(at, HeaderBytes) && Load<uint32_t>(image_.At(at)) == Magic) {
                const auto version = Load<uint32_t>(image_.At(at + 4));
                if (version >= 40 && version < 400) databases_.Add(static_cast<uint32_t>(at), 8);
            }
            if (byte == 0) {
                const uint64_t size = at - start;
                if (size >= 5 && size <= 160 && ContainsAny(Text(start), words_)) names_.Add({static_cast<uint32_t>(start)}, MostNames);
                start = at + 1;
            } else if (byte < 0x20 || byte > 0x7e) {
                start = at + 1;
            }
        }
    }

    void Database(uint64_t at) {
        database_ = at;
        Out line;
        line.Text("database at").Hex(at).Text(" version").Decimal(Load<uint32_t>(image_.At(at + 4))).Write();
        for (uint32_t row = 0; row < HeaderBytes; row += 32) line.Text("header").Hex(row).Text(" ").Bytes(image_.At(at + row), 32).Write();
        FindRegions(at);
        FindStrides(at);
        FindStrings();
        for (uint32_t index = 0; index < regionCount_; ++index) Describe(index);
        Members();
    }

    void FindRegions(uint64_t at) {
        regionCount_ = 0;
        uint32_t first = HeaderBytes;
        for (uint32_t field = 8; field + 8 <= HeaderBytes; field += 4) {
            const uint64_t offset = image_.Offset(Load<uint64_t>(image_.At(at + field)));
            if (!image_.Holds(offset, 16) || offset == at) continue;
            if (regionCount_ == MostRegions || field >= first + 0x120) break;
            if (first == HeaderBytes) first = field;
            bool known = false;
            for (uint32_t index = 0; index < regionCount_; ++index) known = known || regions_[index].begin == offset;
            if (!known) regions_[regionCount_++] = Region{offset, 0, field};
            field += 4;
        }
        for (uint32_t index = 0; index < regionCount_; ++index) {
            uint64_t end = image_.high - regions_[index].begin < LastRegionBytes ? image_.high : regions_[index].begin + LastRegionBytes;
            for (uint32_t other = 0; other < regionCount_; ++other)
                if (regions_[other].begin > regions_[index].begin && regions_[other].begin < end) end = regions_[other].begin;
            if (at > regions_[index].begin && at < end) end = at;
            regions_[index].end = end;
        }
    }

    void FindStrides(uint64_t at) {
        uint32_t first = HeaderBytes;
        for (uint32_t index = 0; index < regionCount_; ++index)
            if (regions_[index].header < first) first = regions_[index].header;
        for (uint32_t index = 0; index < regionCount_; ++index) {
            Region& region = regions_[index];
            const uint64_t extent = region.end - region.begin;
            constexpr uint64_t Alignment = 16;
            uint64_t best = Alignment * 4;
            for (uint32_t field = 8; field < first; field += 4) {
                const auto count = Load<uint32_t>(image_.At(at + field));
                if (count < 32 || extent / count < 4 || extent / count > 256) continue;
                const uint64_t stride = extent / count;
                const uint64_t left = extent - stride * count;
                const uint64_t rest = left < Alignment ? 0 : left;
                if (stride % 4 != 0 || rest > best || (rest == best && count <= region.count)) continue;
                best = rest;
                region.count = count;
                region.stride = static_cast<uint32_t>(stride);
            }
        }
    }

    bool IsText(uint64_t offset) const {
        const Region& pool = regions_[strings_];
        if (offset >= pool.end - pool.begin) return false;
        const uint8_t* at = image_.At(pool.begin + offset);
        return (offset == 0 || at[-1] == 0) && (*at == 0 || (*at >= 0x20 && *at <= 0x7e));
    }

    void FindStrings() {
        uint32_t most = 0;
        for (uint32_t index = 0; index < regionCount_; ++index) {
            uint32_t inside = 0;
            for (uint32_t name = 0; name < names_.size; ++name)
                if (names_.items[name].offset >= regions_[index].begin && names_.items[name].offset < regions_[index].end) ++inside;
            if (inside <= most) continue;
            most = inside;
            strings_ = index;
        }
        Out line;
        line.Text("strings region").Decimal(strings_).Text(" names inside").Decimal(most).Write();
        if (most == 0) return;
        for (uint32_t index = 0; index < regionCount_; ++index) {
            Region& region = regions_[index];
            if (index == strings_ || region.stride == 0) continue;
            for (uint32_t field = 0; field + 4 <= region.stride && region.texts < 4; field += 4) {
                uint32_t good = 0;
                uint32_t filled = 0;
                const uint32_t samples = region.count < 2000 ? region.count : 2000;
                for (uint32_t sample = 0; sample < samples; ++sample) {
                    const auto value = Load<uint32_t>(Record(region, static_cast<uint32_t>(uint64_t{sample} * region.count / samples)) + field);
                    if (!IsText(value)) continue;
                    ++good;
                    if (value > 1) ++filled;
                }
                if (good * 20 >= samples * 19 && filled * 4 >= samples) region.text[region.texts++] = field;
            }
        }
    }

    const uint8_t* Record(const Region& region, uint32_t index) const { return image_.At(region.begin + uint64_t{index} * region.stride); }

    void Describe(uint32_t index) const {
        const Region& region = regions_[index];
        Out line;
        line.Text("region").Decimal(index).Text(" header").Hex(region.header).Text(" at").Hex(region.begin).Text(" bytes").Hex(region.end - region.begin).Text(" count").Decimal(region.count).Text(" stride").Decimal(region.stride).Text(" texts");
        for (uint32_t text = 0; text < region.texts; ++text) line.Decimal(region.text[text]);
        line.Write();
        if (index == strings_ || region.end - region.begin < 64) return;
        const uint32_t stride = region.stride != 0 && region.stride <= 128 ? region.stride : 32;
        const uint64_t records = (region.end - region.begin) / stride;
        for (uint32_t sample = 0; sample < 12 && sample < records; ++sample) {
            const uint64_t at = sample < 4 ? sample : records * (sample - 3) / 9;
            if (at >= records) break;
            line.Text("sample").Decimal(index).Text(" record").Decimal(at).Text(" ").Bytes(image_.At(region.begin + at * stride), stride);
            for (uint32_t text = 0; text < region.texts; ++text) line.Text(text == 0 ? " " : " | ").Text(PoolText(Load<uint32_t>(image_.At(region.begin + at * stride) + region.text[text])));
            line.Write();
        }
    }

    const char* PoolText(uint32_t offset) const { return IsText(offset) ? Text(regions_[strings_].begin + offset) : "?"; }

    BitField FieldBelow(const Region& region, uint32_t limit) const {
        BitField best;
        if (limit < 64 || region.stride < 8) return best;
        const uint32_t bits = BitsFor(limit);
        const uint32_t samples = region.count < 200000 ? region.count : 200000;
        uint32_t mostDistinct = 0;
        auto* const seen = static_cast<uint8_t*>(Host::Allocate(limit / 8 + 1));
        if (seen == nullptr) return best;
        for (uint32_t word = 0; word + 8 <= region.stride; word += 4)
            for (uint32_t shift = 0; shift + bits <= 64; ++shift) {
                if (shift >= 32 && word + 12 <= region.stride) break;
                const BitField field{word, shift, bits, true};
                uint32_t largest = 0;
                uint32_t distinct = 0;
                bool fits = true;
                bool itself = true;
                __builtin_memset(seen, 0, limit / 8 + 1);
                for (uint32_t sample = 0; fits && sample < samples; ++sample) {
                    const auto index = static_cast<uint32_t>(uint64_t{sample} * region.count / samples);
                    const auto value = field.Read(Record(region, index));
                    fits = value < limit;
                    if (!fits) break;
                    itself = itself && value == index;
                    if (value > largest) largest = value;
                    if ((seen[value / 8] >> (value % 8) & 1) != 0) continue;
                    seen[value / 8] = static_cast<uint8_t>(seen[value / 8] | 1u << (value % 8));
                    ++distinct;
                }
                if (!fits || itself || largest < limit / 10 * 9 || distinct <= mostDistinct) continue;
                mostDistinct = distinct;
                best = field;
            }
        Host::Release(seen);
        return best;
    }

    bool LooksLikeCode(uint64_t offset) const {
        if (!image_.Holds(offset, 16) || offset == image_.low) return false;
        const uint8_t* at = image_.At(offset);
        return at[0] == 0x55 && at[1] == 0x48 && at[2] == 0x89 && at[3] == 0xe5;
    }

    uint64_t CodeOf(const Region& region, uint32_t index, const Code& code) const {
        const uint8_t* record = Record(region, index);
        if (code.base == Base::Pointer) return image_.Offset(Load<uint64_t>(record + code.field));
        const auto value = Load<uint32_t>(record + code.field);
        if (value == 0 || value == 0xffffffff) return 0;
        const auto wide = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(value)));
        switch (code.base) {
            case Base::Image: return value;
            case Base::Record: return region.begin + uint64_t{index} * region.stride + wide;
            case Base::Database: return database_ + wide;
            case Base::Pointer:
            case Base::None: break;
        }
        return 0;
    }

    Code FindCode(const Region& region) const {
        Code best;
        uint32_t most = 0;
        const uint32_t samples = region.count < 20000 ? region.count : 20000;
        constexpr Base Bases[] = {Base::Image, Base::Record, Base::Database, Base::Pointer};
        for (const Base base : Bases)
            for (uint32_t field = 0; field + (base == Base::Pointer ? 8 : 4) <= region.stride; field += 4) {
                uint32_t good = 0;
                for (uint32_t sample = 0; sample < samples; ++sample)
                    if (LooksLikeCode(CodeOf(region, static_cast<uint32_t>(uint64_t{sample} * region.count / samples), Code{base, field}))) ++good;
                if (good <= most) continue;
                most = good;
                best = Code{base, field};
            }
        Out line;
        line.Text("code base ").Text(BaseName(best.base)).Text(" field").Decimal(best.field).Text(" starts").Decimal(most).Text(" of").Decimal(samples).Write();
        if (most * 20 < samples) best.base = Base::None;
        return best;
    }

    uint32_t Implementations(bool methods) const {
        uint32_t found = MostRegions;
        uint32_t most = 0;
        for (uint32_t index = 0; index < regionCount_; ++index) {
            const Region& region = regions_[index];
            if (index == strings_ || region.texts == 0) continue;
            uint32_t score = 0;
            const uint32_t samples = region.count < 20000 ? region.count : 20000;
            for (uint32_t sample = 0; sample < samples; ++sample) {
                const uint8_t* record = Record(region, static_cast<uint32_t>(uint64_t{sample} * region.count / samples));
                if (methods) {
                    const char* name = PoolText(Load<uint32_t>(record + region.text[0]));
                    if (Starts(name, "get_") || Starts(name, "set_") || Starts(name, ".ctor")) ++score;
                } else if (region.texts >= 2) {
                    for (uint32_t text = 0; text < 2; ++text) {
                        const char* name = PoolText(Load<uint32_t>(record + region.text[text]));
                        if (Starts(name, "via") || Starts(name, "System") || Starts(name, "app")) {
                            ++score;
                            break;
                        }
                    }
                }
            }
            if (score <= most || score * 50 < samples) continue;
            most = score;
            found = index;
        }
        return found;
    }

    void WriteType(Out& line, const Region& types, const Region& details, const BitField& detail, uint32_t type) const {
        if (type >= types.count || !detail.found) {
            line.Text("type").Decimal(type);
            return;
        }
        const auto index = detail.Read(Record(types, type));
        if (index >= details.count) {
            line.Text("type").Decimal(type);
            return;
        }
        for (uint32_t text = 0; text < details.texts && text < 2; ++text) line.Text(text == 0 ? "" : "|").Text(PoolText(Load<uint32_t>(Record(details, index) + details.text[text])));
    }

    bool WantedType(const Region& types, const Region& details, const BitField& detail, uint32_t type) const {
        const auto index = detail.Read(Record(types, type));
        if (index >= details.count) return false;
        for (uint32_t text = 0; text < details.texts && text < 2; ++text) {
            const char* name = PoolText(Load<uint32_t>(Record(details, index) + details.text[text]));
            for (const char* const* wanted = types_; *wanted != nullptr; ++wanted)
                if (Same(name, *wanted)) return true;
        }
        return false;
    }

    void Members() {
        Out line;
        const uint32_t methodDetails = Implementations(true);
        const uint32_t typeDetails = Implementations(false);
        line.Text("method details region").Decimal(methodDetails).Text(" type details region").Decimal(typeDetails).Write();
        if (methodDetails == MostRegions) return;
        const Region& names = regions_[methodDetails];
        uint32_t methods = MostRegions;
        uint32_t most = 0;
        BitField detail;
        for (uint32_t index = 0; index < regionCount_; ++index) {
            if (index == strings_ || index == methodDetails || regions_[index].count < names.count / 2) continue;
            const auto field = FieldBelow(regions_[index], names.count);
            if (!field.found) continue;
            line.Text("region").Decimal(index).Text(" refers to method details at").Decimal(field.word).Text(" shift").Decimal(field.shift).Text(" bits").Decimal(field.bits).Write();
            if (regions_[index].count <= most) continue;
            most = regions_[index].count;
            methods = index;
            detail = field;
        }
        if (methods == MostRegions) return;
        const Region& region = regions_[methods];
        const Code code = FindCode(region);

        uint32_t types = MostRegions;
        BitField typeDetail;
        if (typeDetails != MostRegions)
            for (uint32_t index = 0; index < regionCount_ && types == MostRegions; ++index) {
                if (index == strings_ || index == typeDetails || index == methods || regions_[index].count < regions_[typeDetails].count || regions_[index].stride < 32) continue;
                typeDetail = FieldBelow(regions_[index], regions_[typeDetails].count);
                if (typeDetail.found) types = index;
            }
        BitField owner;
        if (types != MostRegions) {
            line.Text("types region").Decimal(types).Text(" details at").Decimal(typeDetail.word).Text(" shift").Decimal(typeDetail.shift).Write();
            owner = FieldBelow(region, regions_[types].count);
            line.Text("methods name their type").Text(owner.found ? " at" : " nowhere");
            if (owner.found) line.Decimal(owner.word).Text(" shift").Decimal(owner.shift);
            line.Write();
        }

        Set<Host> wanted(names_.size);
        for (uint32_t index = 0; index < names_.size; ++index)
            if (names_.items[index].offset >= regions_[strings_].begin && names_.items[index].offset < regions_[strings_].end)
                wanted.Add(static_cast<uint32_t>(names_.items[index].offset - regions_[strings_].begin));
        Set<Host> wantedTypes(4096);
        if (owner.found)
            for (uint32_t type = 0; type < regions_[types].count; ++type)
                if (WantedType(regions_[types], regions_[typeDetails], typeDetail, type)) {
                    wantedTypes.Add(type);
                    line.Text("type").Decimal(type).Text(" ");
                    WriteType(line, regions_[types], regions_[typeDetails], typeDetail, type);
                    line.Text(" ").Bytes(Record(regions_[types], type), regions_[types].stride <= 128 ? regions_[types].stride : 128).Write();
                }

        List<Method> found;
        for (uint32_t index = 0; index < region.count; ++index) {
            const auto at = detail.Read(Record(region, index));
            if (at >= names.count) continue;
            const auto name = Load<uint32_t>(Record(names, at) + names.text[0]);
            const auto type = owner.found ? owner.Read(Record(region, index)) : 0xffffffffu;
            if (!wanted.Has(name) && !wantedTypes.Has(type)) continue;
            const auto start = CodeOf(region, index, code);
            found.Add({index, name, type, image_.Holds(start, 16) ? static_cast<uint32_t>(start) : 0}, 6000);
        }
        Set<Host> written(found.size);
        for (uint32_t index = 0; index < found.size; ++index) {
            const Method& method = found.items[index];
            line.Text("method").Decimal(method.record).Text(" ");
            if (owner.found) WriteType(line, regions_[types], regions_[typeDetails], typeDetail, method.type);
            line.Text("::").Text(PoolText(method.name)).Text(" code").Hex(method.code).Text(" ").Bytes(Record(region, method.record), region.stride).Write();
        }
        for (uint32_t index = 0; index < found.size; ++index)
            if (found.items[index].code != 0) Follow(found.items[index].code, written, 2);
    }

    void Follow(uint64_t start, Set<Host>& written, int depth) {
        constexpr uint32_t MostFunctions = 2500;
        constexpr uint32_t Size = 320;
        if (!image_.Holds(start, Size) || written.Has(static_cast<uint32_t>(start)) || written.size >= MostFunctions) return;
        written.Add(static_cast<uint32_t>(start));
        const uint8_t* code = image_.At(start);
        uint32_t size = 16;
        while (size < Size && !(code[size - 1] == 0xcc && code[size - 2] == 0xcc) && !(size % 16 == 0 && LooksLikeCode(start + size))) ++size;
        Out line;
        line.Text("code").Hex(start).Text(" ").Bytes(code, size).Write();
        if (depth == 0) return;
        int followed = 0;
        for (uint32_t at = 0; at + 5 <= size && followed < 3; ++at) {
            if (code[at] != 0xe8 && code[at] != 0xe9) continue;
            const uint64_t target = start + at + 5 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(code + at + 1)));
            if (!image_.Holds(target, Size) || !(LooksLikeCode(target) || target % 16 == 0)) continue;
            Follow(target, written, depth - 1);
            ++followed;
        }
    }

    void Outside() {
        constexpr uint32_t BloomBits = 1u << 22;
        constexpr uint32_t MostTexts = 1500;
        constexpr uint32_t MostUses = 1500;
        List<uint32_t> texts;
        for (uint32_t index = 0; index < names_.size; ++index) {
            const uint32_t offset = names_.items[index].offset;
            if (regionCount_ != 0 && offset >= regions_[strings_].begin && offset < regions_[strings_].end) continue;
            texts.Add(offset, MostTexts);
        }
        Out line;
        for (uint32_t index = 0; index < texts.size; ++index) line.Text("text").Hex(texts.items[index]).Text(" ").Text(Text(texts.items[index])).Write();
        auto* const bloom = static_cast<uint8_t*>(Host::Allocate(BloomBits / 8));
        if (bloom == nullptr || texts.size == 0) {
            Host::Release(bloom);
            return;
        }
        for (uint32_t index = 0; index < BloomBits / 8; ++index) bloom[index] = 0;
        Set<Host> wanted(texts.size);
        for (uint32_t index = 0; index < texts.size; ++index) {
            wanted.Add(texts.items[index]);
            bloom[(texts.items[index] % BloomBits) / 8] = static_cast<uint8_t>(bloom[(texts.items[index] % BloomBits) / 8] | 1u << (texts.items[index] % 8));
        }
        uint32_t uses = 0;
        for (uint64_t at = image_.low; at + 12 < image_.high && uses < MostUses; ++at) {
            const uint64_t target = at + 4 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(image_.At(at))));
            bool pointer = false;
            uint64_t text = target;
            if (at % 8 == 0) {
                const uint64_t pointed = image_.Offset(Load<uint64_t>(image_.At(at)));
                pointer = pointed < image_.high && pointed >= image_.low && wanted.Has(static_cast<uint32_t>(pointed));
                if (pointer) text = pointed;
            }
            if (!pointer) {
                if (target >= image_.high || target < image_.low) continue;
                const auto low = static_cast<uint32_t>(target);
                if ((bloom[(low % BloomBits) / 8] >> (low % 8) & 1) == 0 || !wanted.Has(low)) continue;
                if (at < image_.low + 3 || (image_.At(at)[-1] & 0xc7) != 0x05) continue;
            }
            ++uses;
            const uint64_t from = at - image_.low < 64 ? image_.low : at - 64;
            const uint64_t size = image_.high - from < 192 ? image_.high - from : 192;
            line.Text(pointer ? "pointer" : "use").Hex(at).Text(" of").Hex(text).Text(" from").Hex(from).Text(" ").Bytes(image_.At(from), static_cast<uint32_t>(size)).Write();
        }
        Host::Release(bloom);
    }
};

}
