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

struct Tables {
    static constexpr uint32_t Magic = 0x00424454;
    static constexpr uint32_t HeaderBytes = 0x180;
    static constexpr uint32_t TypeBytes = 80;
    static constexpr uint32_t TypeDetailBytes = 48;
    static constexpr uint32_t MethodBytes = 12;
    static constexpr uint32_t MethodDetailBytes = 12;
    static constexpr uint32_t FieldBytes = 8;
    static constexpr uint32_t FieldDetailBytes = 12;
    static constexpr uint32_t ParameterBytes = 12;
    static constexpr uint32_t TypeMask = 0x7ffff;
    static constexpr uint32_t NameMask = 0xfffffff;

    Image image{};
    uint64_t at = 0;
    uint32_t version = 0;
    uint32_t typeCount = 0;
    uint32_t methodCount = 0;
    uint32_t fieldCount = 0;
    uint32_t typeDetailCount = 0;
    uint32_t fieldDetailCount = 0;
    uint32_t methodDetailCount = 0;
    uint32_t parameterCount = 0;
    uint32_t stringBytes = 0;
    uint32_t dataBytes = 0;
    uint64_t types = 0;
    uint64_t typeDetails = 0;
    uint64_t methods = 0;
    uint64_t methodDetails = 0;
    uint64_t fields = 0;
    uint64_t fieldDetails = 0;
    uint64_t parameters = 0;
    uint64_t strings = 0;
    uint64_t data = 0;

    bool Open(const Image& from, uint64_t database) {
        image = from;
        at = database;
        if (!image.Holds(at, HeaderBytes)) return false;
        version = Word(4);
        typeCount = Word(0x08);
        methodCount = Word(0x14);
        fieldCount = Word(0x18);
        typeDetailCount = Word(0x1c);
        fieldDetailCount = Word(0x20);
        methodDetailCount = Word(0x24);
        parameterCount = Word(0x34);
        stringBytes = Word(0x58);
        dataBytes = Word(0x5c);
        types = Place(0x68);
        typeDetails = Place(0x70);
        methods = Place(0x78);
        methodDetails = Place(0x80);
        fields = Place(0x88);
        fieldDetails = Place(0x90);
        parameters = Place(0xb0);
        strings = Place(0xd8);
        data = Place(0xe0);
        if (version < 82 || version > 84 || typeCount < 2 || stringBytes == 0) return false;
        if (!Table(types, typeCount, TypeBytes) || !Table(typeDetails, typeDetailCount, TypeDetailBytes) || !Table(methods, methodCount, MethodBytes)) return false;
        if (!Table(methodDetails, methodDetailCount, MethodDetailBytes) || !Table(fields, fieldCount, FieldBytes) || !Table(fieldDetails, fieldDetailCount, FieldDetailBytes)) return false;
        if (!Table(parameters, parameterCount, ParameterBytes) || !Table(strings, stringBytes, 1) || !Table(data, dataBytes, 1)) return false;
        return (Load<uint32_t>(Type(1)) & TypeMask) == 1;
    }

    uint32_t Word(uint32_t field) const { return Load<uint32_t>(image.At(at + field)); }
    uint64_t Place(uint32_t field) const { return image.Offset(Load<uint64_t>(image.At(at + field))); }
    bool Table(uint64_t begin, uint32_t count, uint32_t bytes) const { return count != 0 && image.Holds(begin, uint64_t{count} * bytes); }

    const uint8_t* Type(uint32_t type) const { return image.At(types + uint64_t{type} * TypeBytes); }
    const uint8_t* Method(uint32_t method) const { return image.At(methods + uint64_t{method} * MethodBytes); }

    const char* Text(uint32_t offset) const { return offset < stringBytes ? reinterpret_cast<const char*>(image.At(strings + offset)) : ""; }

    uint64_t TypeNames(uint32_t type) const {
        const auto detail = static_cast<uint32_t>(Load<uint64_t>(Type(type) + 8) >> 38 & 0x3ffff);
        return detail < typeDetailCount ? Load<uint64_t>(image.At(typeDetails + uint64_t{detail} * TypeDetailBytes)) : 0;
    }
    const char* TypeName(uint32_t type) const { return Text(static_cast<uint32_t>(TypeNames(type)) & NameMask); }
    const char* TypeSpace(uint32_t type) const { return Text(static_cast<uint32_t>(TypeNames(type) >> 28) & NameMask); }
    uint32_t TypeOwner(uint32_t type) const { return static_cast<uint32_t>(Load<uint64_t>(Type(type)) >> 38) & TypeMask; }
    uint32_t TypeParent(uint32_t type) const { return static_cast<uint32_t>(Load<uint64_t>(Type(type)) >> 19) & TypeMask; }
    uint32_t TypeSize(uint32_t type) const { return Load<uint32_t>(Type(type) + 0x14); }
    uint64_t TypeObject(uint32_t type) const { return Load<uint64_t>(Type(type) + 0x38); }
    uint64_t TypeMark(uint32_t type) const { return Load<uint64_t>(Type(type) + 0x40); }

    uint32_t MethodType(uint32_t method) const { return Load<uint32_t>(Method(method)) & TypeMask; }
    const uint8_t* MethodDetail(uint32_t method) const {
        const uint32_t detail = Load<uint32_t>(Method(method) + 4) & TypeMask;
        return detail < methodDetailCount ? image.At(methodDetails + uint64_t{detail} * MethodDetailBytes) : nullptr;
    }
    const char* MethodName(uint32_t method) const {
        const uint8_t* detail = MethodDetail(method);
        return detail == nullptr ? "" : Text(Load<uint32_t>(detail + 8) & NameMask);
    }
    int32_t MethodCode(uint32_t method) const { return Load<int32_t>(Method(method) + 8); }
    uint32_t MethodParameters(uint32_t method) const { return Load<uint32_t>(Method(method)) >> 19 | Load<uint32_t>(Method(method) + 4) >> 19 << 13; }

    uint64_t FieldWord(uint32_t field) const { return Load<uint64_t>(image.At(fields + uint64_t{field} * FieldBytes)); }
    const uint8_t* FieldDetail(uint32_t field) const {
        const uint32_t detail = static_cast<uint32_t>(FieldWord(field) >> 19) & TypeMask;
        return detail < fieldDetailCount ? image.At(fieldDetails + uint64_t{detail} * FieldDetailBytes) : nullptr;
    }
};

template <class T>
void Sort(T* items, uint32_t count) {
    const auto sink = [&](uint32_t from, uint32_t end) {
        for (uint32_t child = from * 2 + 1; child < end; child = from * 2 + 1) {
            if (child + 1 < end && items[child] < items[child + 1]) ++child;
            if (!(items[from] < items[child])) return;
            const T held = items[from];
            items[from] = items[child];
            items[child] = held;
            from = child;
        }
    };
    for (uint32_t from = count / 2; from-- > 0;) sink(from, count);
    for (uint32_t end = count; end > 1;) {
        --end;
        const T held = items[0];
        items[0] = items[end];
        items[end] = held;
        sink(0, end);
    }
}

struct Accessor {
    bool found = false;
    uint8_t bytes = 0;
    uint32_t field = 0;
};

inline Accessor DecodeAccessor(const uint8_t* code, uint32_t size, uint8_t base) {
    const auto field = [&](uint32_t at, uint8_t bytes) {
        Accessor accessor;
        if (at >= size || (code[at] & 7) != base) return accessor;
        const uint8_t form = code[at] >> 6;
        if ((form == 1 && at + 2 > size) || (form == 2 && at + 5 > size) || form == 3) return accessor;
        accessor.found = true;
        accessor.bytes = bytes;
        accessor.field = form == 0 ? 0 : form == 1 ? code[at + 1] : Load<uint32_t>(code + at + 1);
        accessor.found = accessor.field < 0x100000;
        return accessor;
    };
    for (uint32_t at = 0; at + 4 <= size; ++at) {
        Accessor accessor;
        if (code[at] == 0xc5 && code[at + 1] == 0xfa && code[at + 2] == 0x10) accessor = field(at + 3, 4);
        else if (code[at] == 0xf3 && code[at + 1] == 0x0f && code[at + 2] == 0x10) accessor = field(at + 3, 4);
        else if (code[at] == 0x48 && code[at + 1] == 0x8b) accessor = field(at + 2, 8);
        else if (code[at] == 0x0f && (code[at + 1] == 0xb6 || code[at + 1] == 0xbe)) accessor = field(at + 2, 1);
        else if (code[at] == 0x8a) accessor = field(at + 1, 1);
        else if (code[at] == 0x8b) accessor = field(at + 1, 4);
        if (accessor.found) return accessor;
        if (code[at] == 0xe8 || code[at] == 0xe9 || code[at] == 0xc3) return {};
    }
    return {};
}

template <class Host>
class Reader {
public:
    Reader(const Image& image, const char* const* words, const char* const* types) : image_(image), words_(words), typeNames_(types) {}

    bool Run() {
        Out line;
        if (!Open()) {
            line.Text("no database with a known layout").Write();
            return false;
        }
        FindCodeBase();
        ChooseTypes();
        ChooseMethods();
        FindCallers();
        line.Text("done, lines").Decimal(Out::Written()).Write();
        return true;
    }

    void Live() {
        constexpr uint32_t MostShown = 12;
        Out line;
        line.Text("objects, round").Decimal(++rounds_).Write();
        uint32_t shown = 0;
        for (uint32_t index = 0; index < globals_.size; ++index) {
            const uint32_t global = globals_.items[index];
            uint64_t object = 0;
            uint64_t mark = 0;
            if (!Host::Read(Address(global), &object, 8) || !IsPointer(object) || !Host::Read(object, &mark, 8)) continue;
            const uint64_t table = image_.Offset(mark);
            if (!image_.Holds(table, 8) && MarkedType(mark) == 0) continue;
            line.Text("object at").Hex(object).Text(" from image").Hex(global).Text(" table").Hex(image_.Holds(table, 8) ? table : mark).Write();
            if (shown < MostShown && Search(object, 0)) ++shown;
        }
        shown_.size = 0;
    }

    bool Lower(float factor) {
        Out line;
        if (rateObject_ == 0 || rateField_ == 0 || !Host::Read(rateObject_ + rateField_, &rate_, sizeof(rate_))) {
            line.Text("no render scale to try").Write();
            return false;
        }
        line.Text("render scale at").Hex(rateObject_).Text(" field").Hex(rateField_).Text(" is").Hex(Bits(rate_));
        lowered_ = rate_ * factor;
        const bool sensible = rate_ >= 0.25f && rate_ <= 2.0f;
        const bool stored = sensible && Host::Store(rateObject_ + rateField_, &lowered_, sizeof(lowered_));
        line.Text(stored ? ", trying" : ", left alone");
        if (stored) line.Hex(Bits(lowered_));
        line.Write();
        return stored;
    }

    void Restore() {
        Out line;
        float now = 0;
        if (!Host::Read(rateObject_ + rateField_, &now, sizeof(now))) return;
        line.Text("render scale is now").Hex(Bits(now));
        const bool restored = Bits(now) == Bits(lowered_) && Host::Store(rateObject_ + rateField_, &rate_, sizeof(rate_));
        line.Text(restored ? ", restored" : ", changed by the game").Write();
    }

private:
    using Out = typename Host::Out;
    template <class T>
    using List = typename Array<Host>::template Of<T>;

    static constexpr uint32_t MostChosen = 400;
    static constexpr uint32_t MostMethods = 12000;
    static constexpr uint32_t MostFunctions = 4000;
    static constexpr uint32_t MostGlobals = 600;
    static constexpr uint32_t RowBytes = 64;
    static constexpr uint32_t CodeRow = 512;

    Image image_;
    const char* const* words_;
    const char* const* typeNames_;
    Tables tables_;
    bool hasCode_ = false;
    bool asksHost_ = true;
    int64_t codeBase_ = 0;
    List<uint64_t> codes_;
    List<uint32_t> chosen_;
    List<uint32_t> globals_;
    List<uint64_t> shown_;
    List<uint32_t> setters_;
    uint32_t rounds_ = 0;
    uint32_t configField_ = 0;
    uint32_t configType_ = 0;
    uint32_t rateField_ = 0;
    uint32_t rateType_ = 0;
    uint64_t rateObject_ = 0;
    float rate_ = 0;
    float lowered_ = 0;

    uint64_t Address(uint64_t offset) const { return reinterpret_cast<uint64_t>(image_.base) + offset; }

    bool Open() {
        bool open = false;
        Out line;
        for (uint64_t at = (image_.low + 3) / 4 * 4; image_.Holds(at, Tables::HeaderBytes); at += 4) {
            if (Load<uint32_t>(image_.At(at)) != Tables::Magic) continue;
            Tables found;
            const bool known = found.Open(image_, at);
            line.Text("database at").Hex(at).Text(" version").Decimal(Load<uint32_t>(image_.At(at + 4))).Text(known ? " types" : " unknown layout, types").Decimal(found.typeCount).Text(" methods").Decimal(found.methodCount).Write();
            if (!known) continue;
            tables_ = found;
            open = true;
        }
        return open;
    }

    bool LooksLikeStart(uint64_t offset) const {
        if (offset % 16 != 0 || !image_.Holds(offset, 16) || offset <= image_.low) return false;
        const uint8_t* at = image_.At(offset);
        if (at[0] == 0x55 && at[1] == 0x48 && at[2] == 0x89 && at[3] == 0xe5) return true;
        return at[-1] == 0xcc || at[-1] == 0xc3 || at[-1] == 0x90;
    }

    bool IsFunction(uint64_t offset) const {
        if (!image_.Holds(offset, 16)) return false;
        const int known = asksHost_ ? Host::Function(Address(offset)) : -1;
        return known < 0 ? LooksLikeStart(offset) : known != 0;
    }

    void FindCodeBase() {
        constexpr uint32_t Samples = 96;
        constexpr uint32_t Quick = 8;
        int32_t samples[Samples];
        uint32_t count = 0;
        const uint32_t step = tables_.methodCount / (Samples * 4) + 1;
        for (uint32_t method = 1; method < tables_.methodCount && count < Samples; method += step)
            if (const int32_t code = tables_.MethodCode(method); code != 0) samples[count++] = code;
        Out line;
        uint32_t best = 0;
        for (uint32_t first = 0; first < 4 && first < count && best * 4 < count * 3; ++first)
            for (uint64_t start = (image_.low + 15) / 16 * 16; image_.Holds(start, 16); start += 16) {
                if (!LooksLikeStart(start)) continue;
                const int64_t base = static_cast<int64_t>(start) - samples[first];
                uint32_t good = 0;
                uint32_t sample = 0;
                for (; sample < count; ++sample) {
                    if (LooksLikeStart(static_cast<uint64_t>(base + samples[sample]))) ++good;
                    if (sample + 1 == Quick && good * 4 < Quick * 3) break;
                }
                if (sample < count || good <= best) continue;
                best = good;
                codeBase_ = base;
            }
        hasCode_ = count != 0 && best * 2 > count;
        uint32_t functions = 0;
        for (uint32_t sample = 0; hasCode_ && sample < count; ++sample)
            if (IsFunction(static_cast<uint64_t>(codeBase_ + samples[sample]))) ++functions;
        asksHost_ = functions * 2 > count;
        line.Text("code base").Hex(static_cast<uint64_t>(codeBase_)).Text(" starts").Decimal(best).Text(" functions").Decimal(functions).Text(" of").Decimal(count).Text(hasCode_ ? "" : ", refused").Text(asksHost_ ? "" : ", functions unknown to the host").Write();
        if (!hasCode_) FindDecoders();
        for (uint32_t method = 0; hasCode_ && method < tables_.methodCount; ++method)
            if (const uint64_t code = CodeOf(method); code != 0) codes_.Add(code << 32 | method, 0x7fffffff);
        Sort(codes_.items, codes_.size);
    }

    void FindDecoders() const {
        constexpr uint32_t Most = 40;
        Out line;
        uint32_t found = 0;
        for (uint64_t at = image_.low; at + 16 < image_.high && found < Most; ++at) {
            const uint8_t* const code = image_.At(at);
            if (code[0] != 0x48 || code[1] != 0x63 || code[3] != 0x48 || code[4] != 0x8d || (code[5] & 0xc7) != 0x05 || code[10] != 0x48 || code[11] != 0x01) continue;
            ++found;
            line.Text("offset decoder at").Hex(at).Text(" base").Hex(at + 10 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(code + 6)))).Write();
        }
    }

    uint64_t CodeOf(uint32_t method) const {
        const int32_t code = tables_.MethodCode(method);
        if (!hasCode_ || code == 0) return 0;
        const auto offset = static_cast<uint64_t>(codeBase_ + code);
        return image_.Holds(offset, 16) ? offset : 0;
    }

    uint32_t MethodAt(uint64_t code) const {
        uint32_t low = 0;
        uint32_t high = codes_.size;
        while (low < high) {
            const uint32_t middle = low + (high - low) / 2;
            if (codes_.items[middle] >> 32 < code) low = middle + 1;
            else high = middle;
        }
        return low < codes_.size && codes_.items[low] >> 32 == code ? static_cast<uint32_t>(codes_.items[low]) : 0xffffffff;
    }

    void WriteType(Out& line, uint32_t type) const {
        if (type == 0 || type >= tables_.typeCount) {
            line.Text("none");
            return;
        }
        uint32_t chain[4];
        uint32_t depth = 0;
        for (uint32_t owner = type; owner != 0 && owner < tables_.typeCount && depth < 4; owner = tables_.TypeOwner(owner)) chain[depth++] = owner;
        if (const char* space = tables_.TypeSpace(chain[depth - 1]); *space != 0) line.Text(space).Text(".");
        while (depth-- > 0) line.Text(tables_.TypeName(chain[depth])).Text(depth == 0 ? "" : ".");
    }

    bool Named(uint32_t type, const char* name) const {
        const uint32_t owner = tables_.TypeOwner(type);
        const char* const parts[] = {tables_.TypeSpace(type), owner != 0 && owner < tables_.typeCount ? tables_.TypeName(owner) : "", tables_.TypeName(type)};
        for (const char* part : parts) {
            if (*part == 0) continue;
            if (!Starts(name, part)) return false;
            name += Length(part);
            if (*name == '.') ++name;
        }
        return *name == 0;
    }

    bool Chosen(uint32_t type) const {
        for (uint32_t index = 0; index < chosen_.size; ++index)
            if (chosen_.items[index] == type) return true;
        return false;
    }

    uint32_t MarkedType(uint64_t mark) const {
        for (uint32_t index = 0; index < chosen_.size; ++index)
            if (mark != 0 && tables_.TypeMark(chosen_.items[index]) == mark) return chosen_.items[index];
        return 0;
    }

    void ChooseTypes() {
        Out line;
        for (uint32_t type = 1; type < tables_.typeCount; ++type) {
            bool wanted = false;
            for (const char* const* name = typeNames_; *name != nullptr && !wanted; ++name) wanted = Named(type, *name);
            if (!wanted || !chosen_.Add(type, MostChosen)) continue;
            line.Text("type").Decimal(type).Text(" ");
            WriteType(line, type);
            line.Text(" parent ");
            WriteType(line, tables_.TypeParent(type));
            line.Text(" size").Hex(tables_.TypeSize(type)).Text(" object").Hex(tables_.TypeObject(type)).Text(" mark").Hex(tables_.TypeMark(type)).Write();
        }
        uint32_t others = 0;
        for (uint32_t type = 1; type < tables_.typeCount && others < 1500; ++type) {
            if (!ContainsAny(tables_.TypeName(type), words_) || Chosen(type)) continue;
            line.Text("also type").Decimal(type).Text(" ");
            WriteType(line, type);
            line.Write();
            ++others;
        }
    }

    Accessor AccessorOf(uint32_t method) const {
        constexpr uint32_t Size = 64;
        const uint64_t code = CodeOf(method);
        if (code == 0 || !image_.Holds(code, Size)) return {};
        const auto direct = DecodeAccessor(image_.At(code), Size, 6);
        if (direct.found) return direct;
        for (uint32_t at = 0; at + 5 <= Size; ++at) {
            const uint8_t byte = image_.At(code)[at];
            if (byte != 0xe8 && byte != 0xe9) continue;
            const uint64_t target = code + at + 5 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(image_.At(code + at + 1))));
            if (image_.Holds(target, Size) && IsFunction(target)) return DecodeAccessor(image_.At(target), Size, 7);
        }
        return {};
    }

    void ChooseMethods() {
        constexpr uint32_t Short = 48;
        Out line;
        List<uint32_t> follow;
        uint32_t listed = 0;
        for (uint32_t method = 1; method < tables_.methodCount && listed < MostMethods; ++method) {
            const uint32_t type = tables_.MethodType(method);
            const char* const name = tables_.MethodName(method);
            const bool ofChosen = Chosen(type);
            const bool named = ContainsAny(name, words_);
            if (!ofChosen && !named) continue;
            ++listed;
            const uint64_t code = CodeOf(method);
            line.Text("method").Decimal(method).Text(" ");
            WriteType(line, type);
            line.Text("::").Text(name);
            WriteParameters(line, method);
            line.Text(" code").Hex(code);
            if (code == 0) line.Text(" stored").Hex(static_cast<uint32_t>(tables_.MethodCode(method)));
            if (const auto accessor = AccessorOf(method); accessor.found) {
                line.Text(" field").Hex(accessor.field).Text(" bytes").Decimal(accessor.bytes);
                if (ofChosen && accessor.bytes == 8 && Same(name, "get_RenderConfig")) {
                    configField_ = accessor.field;
                    configType_ = Returned(method);
                }
                if (ofChosen && accessor.bytes == 4 && Same(name, "get_ImageQualityRate")) {
                    rateField_ = accessor.field;
                    rateType_ = type;
                }
            }
            if (code != 0 && image_.Holds(code, Short)) line.Text(" ").Bytes(image_.At(code), Short);
            line.Write();
            if (code == 0) continue;
            if (ofChosen || named) follow.Add(method, MostMethods);
            if (ofChosen && named && Starts(name, "set")) setters_.Add(static_cast<uint32_t>(code), 400);
        }
        for (uint32_t index = 0; index < chosen_.size; ++index) {
            const uint32_t type = chosen_.items[index];
            for (uint32_t field = 1; field < tables_.fieldCount; ++field) {
                const uint64_t word = tables_.FieldWord(field);
                if ((word & Tables::TypeMask) != type) continue;
                const uint8_t* const detail = tables_.FieldDetail(field);
                if (detail == nullptr) continue;
                line.Text("field ");
                WriteType(line, type);
                line.Text("::").Text(tables_.Text(Load<uint32_t>(detail + 8) & Tables::NameMask)).Text(" at").Hex(Load<uint32_t>(detail + 4) & 0x3ffffff).Text(" type ");
                WriteType(line, static_cast<uint32_t>(word >> 38) & Tables::TypeMask);
                line.Write();
            }
        }
        Set<Host> written(MostFunctions);
        for (uint32_t index = 0; index < chosen_.size; ++index) FollowTable(chosen_.items[index], written);
        for (int important = 1; important >= 0; --important)
            for (uint32_t index = 0; index < follow.size; ++index) {
                const uint32_t method = follow.items[index];
                const bool both = Chosen(tables_.MethodType(method)) && ContainsAny(tables_.MethodName(method), words_);
                if (both == (important != 0)) Follow(CodeOf(method), written, both ? 3 : 0);
            }
    }

    void WriteParameters(Out& line, uint32_t method) const {
        constexpr uint32_t Most = 6;
        const uint32_t at = tables_.MethodParameters(method);
        if (at >= tables_.dataBytes || tables_.dataBytes - at < 8 + Most * 4) return;
        const uint8_t* const list = image_.At(tables_.data + at);
        const uint32_t count = Load<uint16_t>(list);
        line.Text("(");
        for (uint32_t index = 0; index < count && index < Most; ++index) {
            const uint32_t parameter = Load<uint32_t>(list + 8 + index * 4);
            if (parameter >= tables_.parameterCount) break;
            line.Text(index == 0 ? "" : ", ");
            WriteType(line, Load<uint32_t>(image_.At(tables_.parameters + uint64_t{parameter} * Tables::ParameterBytes + 8)) & Tables::TypeMask);
        }
        line.Text("):");
        WriteType(line, ReturnType(list));
    }

    uint32_t Returned(uint32_t method) const {
        const uint32_t at = tables_.MethodParameters(method);
        const uint32_t type = at < tables_.dataBytes && tables_.dataBytes - at >= 8 ? ReturnType(image_.At(tables_.data + at)) : 0;
        return type < tables_.typeCount ? type : 0;
    }

    uint32_t ReturnType(const uint8_t* list) const {
        const uint32_t parameter = Load<uint32_t>(list + 4);
        return parameter < tables_.parameterCount ? Load<uint32_t>(image_.At(tables_.parameters + uint64_t{parameter} * Tables::ParameterBytes + 8)) & Tables::TypeMask : 0;
    }

    void FollowTable(uint32_t type, Set<Host>& written) {
        constexpr uint32_t Entries = 12;
        uint64_t object[16];
        uint64_t table[Entries];
        const uint64_t address = tables_.TypeObject(type);
        if (address < 0x10000 || !Host::Read(address, object, sizeof(object)) || !image_.Holds(image_.Offset(object[0]), sizeof(table))) return;
        __builtin_memcpy(table, image_.At(image_.Offset(object[0])), sizeof(table));
        Out line;
        line.Text("type object ");
        WriteType(line, type);
        line.Text(" ").Bytes(reinterpret_cast<const uint8_t*>(object), sizeof(object)).Write();
        for (uint32_t entry = 0; entry < Entries; ++entry) {
            const uint64_t code = image_.Offset(table[entry]);
            if (!IsFunction(code)) break;
            line.Text("type function ");
            WriteType(line, type);
            line.Decimal(entry).Text(" code").Hex(code).Write();
            Follow(code, written, 1);
        }
    }

    uint32_t SizeOf(uint64_t start, uint32_t most) const {
        uint32_t size = 16;
        while (size < most && image_.Holds(start + size, 16) && !IsFunction(start + size)) size += 16;
        return size;
    }

    void NoteGlobals(uint64_t start, uint32_t size) {
        const uint8_t* const code = image_.At(start);
        for (uint32_t at = 0; at + 7 <= size; ++at) {
            if ((code[at] != 0x48 && code[at] != 0x4c) || code[at + 1] != 0x8b || (code[at + 2] & 0xc7) != 0x05) continue;
            const uint64_t global = start + at + 7 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(code + at + 3)));
            if (global % 8 != 0 || !image_.Holds(global, 8)) continue;
            bool known = false;
            for (uint32_t index = 0; index < globals_.size && !known; ++index) known = globals_.items[index] == global;
            if (!known) globals_.Add(static_cast<uint32_t>(global), MostGlobals);
        }
    }

    void Follow(uint64_t start, Set<Host>& written, int depth) {
        constexpr uint32_t Largest = 2048;
        constexpr int MostCalls = 8;
        if (start == 0 || !image_.Holds(start, Largest + 16) || written.Has(static_cast<uint32_t>(start)) || written.size >= MostFunctions) return;
        written.Add(static_cast<uint32_t>(start));
        const uint32_t size = SizeOf(start, Largest);
        Out line;
        for (uint32_t row = 0; row < size; row += CodeRow) {
            line.Text("code").Hex(start + row);
            if (row == 0)
                if (const uint32_t method = MethodAt(start); method != 0xffffffff) {
                    line.Text(" ");
                    WriteType(line, tables_.MethodType(method));
                    line.Text("::").Text(tables_.MethodName(method));
                }
            line.Text(" ").Bytes(image_.At(start + row), size - row < CodeRow ? size - row : CodeRow).Write();
        }
        if (depth > 0) NoteGlobals(start, size);
        if (depth == 0) return;
        int followed = 0;
        for (uint32_t at = 0; at + 5 <= size && followed < MostCalls; ++at) {
            const uint8_t byte = image_.At(start)[at];
            if (byte != 0xe8 && byte != 0xe9) continue;
            const uint64_t target = start + at + 5 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(image_.At(start + at + 1))));
            if (target % 16 != 0 || !IsFunction(target)) continue;
            Follow(target, written, depth - 1);
            ++followed;
        }
    }

    void FindCallers() {
        constexpr uint32_t MostCallers = 600;
        constexpr uint32_t Farthest = 16384;
        if (setters_.size == 0) return;
        Out line;
        Set<Host> wanted(setters_.size);
        Set<Host> written(MostCallers);
        for (uint32_t index = 0; index < setters_.size; ++index) wanted.Add(setters_.items[index]);
        uint32_t callers = 0;
        for (uint64_t at = image_.low; at + 8 < image_.high && callers < MostCallers; ++at) {
            const uint8_t byte = *image_.At(at);
            if (byte != 0xe8 && byte != 0xe9) continue;
            const uint64_t target = at + 5 + static_cast<uint64_t>(static_cast<int64_t>(Load<int32_t>(image_.At(at + 1))));
            if (!image_.Holds(target, 16) || !wanted.Has(static_cast<uint32_t>(target))) continue;
            uint64_t start = at / 16 * 16;
            while (at - start < Farthest && start > image_.low && !IsFunction(start)) start -= 16;
            if (!IsFunction(start)) continue;
            ++callers;
            line.Text("call at").Hex(at).Text(" in").Hex(start);
            WriteMethodName(line, start);
            line.Text(" to").Hex(target);
            WriteMethodName(line, target);
            const uint64_t from = at - start < 160 ? start : at - 160;
            line.Text(" from").Hex(from).Text(" ").Bytes(image_.At(from), 224).Write();
            if (at - start < 2048) Follow(start, written, 0);
        }
    }

    void WriteMethodName(Out& line, uint64_t code) const {
        const uint32_t method = MethodAt(code);
        if (method == 0xffffffff) return;
        line.Text(" ");
        WriteType(line, tables_.MethodType(method));
        line.Text("::").Text(tables_.MethodName(method));
    }

    static uint32_t Bits(float value) { return __builtin_bit_cast(uint32_t, value); }
    static bool IsPointer(uint64_t value) { return value >= 0x10000 && value % 8 == 0 && value >> 48 == 0; }

    void Show(uint64_t object, uint32_t size) {
        for (uint32_t index = 0; index < shown_.size; ++index)
            if (shown_.items[index] == object) return;
        shown_.Add(object, 4096);
        Out line;
        for (uint32_t row = 0; row < size; row += RowBytes) {
            uint8_t bytes[RowBytes];
            if (!Host::Read(object + row, bytes, RowBytes)) return;
            bool empty = true;
            for (const uint8_t byte : bytes) empty = empty && byte == 0;
            if (!empty) line.Text("memory").Hex(object).Text(" at").Hex(row).Text(" ").Bytes(bytes, RowBytes).Write();
        }
    }

    bool Search(uint64_t object, int depth) {
        constexpr uint32_t Root = 0x8000;
        constexpr uint32_t ShownRoot = 0x3000;
        constexpr uint32_t Largest = 0x6000;
        uint64_t mark = 0;
        if (!Host::Read(object, &mark, 8)) return false;
        const uint32_t own = MarkedType(mark);
        uint32_t size = own != 0 ? tables_.TypeSize(own) : Root;
        if (size < RowBytes) size = RowBytes;
        if (own != 0 && size > Largest) size = Largest;
        if (own != 0) Show(object, size);
        if (own != 0 && own == rateType_) rateObject_ = object;
        bool found = own != 0;
        for (uint32_t at = 0; at < size; at += RowBytes) {
            uint64_t words[RowBytes / 8];
            if (!Host::Read(object + at, words, sizeof(words))) break;
            for (uint32_t word = 0; word < RowBytes / 8; ++word) {
                const uint32_t field = at + word * 8;
                uint64_t first = 0;
                if (field == 0 || !IsPointer(words[word]) || !Host::Read(words[word], &first, 8)) continue;
                uint32_t type = MarkedType(first);
                const bool expected = type == 0 && own == 0 && field == configField_ && IsPointer(first);
                if (type == 0 && !expected) continue;
                found = true;
                Out line;
                line.Text("object").Hex(object).Text(" holds at").Hex(field).Text(" ");
                if (expected) line.Text("perhaps ");
                WriteType(line, expected ? configType_ : type);
                line.Text(" at").Hex(words[word]).Write();
                if (expected) {
                    Show(words[word], tables_.TypeSize(configType_) < Largest ? tables_.TypeSize(configType_) : Largest);
                    if (configType_ == rateType_) rateObject_ = words[word];
                } else if (depth < 2) Search(words[word], depth + 1);
            }
        }
        if (found && own == 0) Show(object, ShownRoot);
        return found;
    }
};

}
