#include "TypeDatabase.hpp"
#include "TypeDatabaseNames.hpp"

#include <new>

#include "Commands.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

std::vector<std::string> lines;

struct Host {
    static void* Allocate(size_t size) { return std::malloc(size); }
    static void Release(void* memory) { std::free(memory); }
    static bool Read(uint64_t address, void* value, size_t size) {
        if (address < 4096) return false;
        std::memcpy(value, reinterpret_cast<const void*>(address), size);
        return true;
    }
    static bool Store(uint64_t address, const void* value, size_t size) {
        std::memcpy(reinterpret_cast<void*>(address), value, size);
        return true;
    }
    static inline uint32_t* waitedFor = nullptr;
    static inline int waits = 0;
    static bool Wait(int) {
        if (waitedFor != nullptr) *waitedFor = 7;
        return ++waits < 4;
    }

    class Out {
    public:
        Out& Text(const char* value) { text_ += value; return *this; }
        Out& Hex(uint64_t value) { char digits[32]; std::snprintf(digits, sizeof(digits), " 0x%llx", static_cast<unsigned long long>(value)); text_ += digits; return *this; }
        Out& Decimal(uint64_t value) { text_ += " " + std::to_string(value); return *this; }
        Out& Bytes(const uint8_t* bytes, uint32_t count) {
            char digits[4];
            for (uint32_t index = 0; index < count; ++index) {
                std::snprintf(digits, sizeof(digits), "%02x", bytes[index]);
                text_ += digits;
            }
            return *this;
        }
        void Write() { lines.push_back(text_); text_.clear(); }
        static uint64_t Written() { return lines.size(); }

    private:
        std::string text_;
    };
};

constexpr uint64_t Low = 0x4000;
constexpr uint32_t TypeCount = 3001;
constexpr uint32_t MethodsPerType = 12;
constexpr uint32_t MethodCount = TypeCount * MethodsPerType + 5;
constexpr uint32_t WantedType = 1234;

struct Builder {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(Low + 0x4000, 0);
    std::vector<std::pair<uint64_t, uint64_t>> pointers;

    uint64_t Place(const void* data, size_t size, size_t alignment = 16) {
        while (bytes.size() % alignment != 0) bytes.push_back(0);
        const uint64_t at = bytes.size();
        bytes.insert(bytes.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        return at;
    }
};

struct Strings {
    std::string pool = std::string(1, '\0');
    std::map<std::string, uint32_t> known;

    uint32_t Add(const std::string& text) {
        if (text.empty()) return 0;
        const auto [entry, added] = known.try_emplace(text, static_cast<uint32_t>(pool.size()));
        if (added) pool += text + '\0';
        return entry->second;
    }
};

template <class T>
uint64_t PlaceAll(Builder& builder, const std::vector<T>& values) { return builder.Place(values.data(), values.size() * sizeof(T)); }

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::printf("failed: %s\n", what);
    ++failures;
}

const std::string* Line(const std::string& start, const std::string& part) {
    for (const auto& line : lines)
        if (line.starts_with(start) && line.find(part) != std::string::npos) return &line;
    return nullptr;
}

enum class Form { Offset, Relative };

void Run(Form form, bool shuffled) {
    lines.clear();
    Builder builder;
    Strings strings;
    std::vector<uint64_t> functions;
    for (uint32_t index = 0; index < MethodCount; ++index) {
        std::vector<uint8_t> code{0x55, 0x48, 0x89, 0xe5, 0xc5, 0xfa, 0x11, 0x47, static_cast<uint8_t>(index), 0x5d, 0xc3};
        while (code.size() < 32) code.push_back(0xcc);
        functions.push_back(builder.Place(code.data(), code.size()));
    }
    const char plain[] = "engine/local_config.ini";
    const auto plainText = builder.Place(plain, sizeof(plain));
    std::vector<uint8_t> use{0x55, 0x48, 0x89, 0xe5, 0x48, 0x8d, 0x05, 0, 0, 0, 0, 0xc3};
    const auto user = builder.Place(use.data(), use.size());
    const auto distance = static_cast<int32_t>(static_cast<int64_t>(plainText) - static_cast<int64_t>(user + 11));
    std::memcpy(builder.bytes.data() + user + 7, &distance, 4);

    std::vector<uint32_t> typeDetails;
    std::vector<uint32_t> methodDetails;
    std::vector<uint64_t> types;
    struct Record { uint32_t words[3]; };
    std::vector<Record> methods;
    for (uint32_t type = 0; type < TypeCount; ++type) {
        const bool wanted = type == WantedType;
        const uint32_t detail = (type * 7) % TypeCount;
        if (typeDetails.size() < TypeCount * 12) typeDetails.resize(TypeCount * 12);
        typeDetails[detail * 12] = strings.Add(wanted ? "RenderConfig" : "Type" + std::to_string(type));
        typeDetails[detail * 12 + 1] = strings.Add(wanted ? "via.render" : type % 3 == 0 ? "via.test" : type % 3 == 1 ? "app.test" : "System.Test");
        typeDetails[detail * 12 + 2] = 0x80000000u + type;
        types.push_back(type | uint64_t{type / 10} << 19);
        types.push_back(uint64_t{detail} << 19 | 0x7ffff);
        for (int word = 0; word < 8; ++word) types.push_back(0x1122334455667788u * (type + 1));
    }
    methodDetails.resize(MethodCount * 3);
    for (uint32_t index = 0; index < MethodCount; ++index) {
        const uint32_t detail = (index * 11) % MethodCount;
        const uint32_t type = index / MethodsPerType % TypeCount;
        std::string name = (index % 3 == 0 ? "get_Value" : index % 3 == 1 ? "set_Value" : "run") + std::to_string(index % 97);
        if (type == WantedType && index % MethodsPerType == 4) name = "set_ImageQualityRate";
        methodDetails[detail * 3] = 0xabc00000u + index;
        methodDetails[detail * 3 + 1] = 0xffff0000u | (index & 0xff);
        methodDetails[detail * 3 + 2] = strings.Add(name);
        const uint64_t word = type | uint64_t{detail} << 19 | uint64_t{index & 0x3ffffff} << 38;
        methods.push_back({{static_cast<uint32_t>(word), static_cast<uint32_t>(word >> 32), static_cast<uint32_t>(functions[index])}});
    }
    std::vector<uint8_t> header(0x100, 0);
    const auto database = builder.Place(header.data(), header.size());
    const auto placeStrings = [&] { return builder.Place(strings.pool.data(), strings.pool.size()); };
    uint64_t pool = shuffled ? placeStrings() : 0;
    const auto typesAt = PlaceAll(builder, types);
    const auto typeDetailsAt = PlaceAll(builder, typeDetails);
    const auto methodsAt = PlaceAll(builder, methods);
    const auto methodDetailsAt = PlaceAll(builder, methodDetails);
    if (!shuffled) pool = placeStrings();
    const auto tail = builder.Place("\1\2\3\4\5\6\7", 8);
    builder.bytes.resize(builder.bytes.size() + 0x400);
    if (form == Form::Relative)
        for (uint32_t index = 0; index < MethodCount; ++index) {
            const auto record = methodsAt + index * sizeof(Record);
            const auto relative = static_cast<uint32_t>(functions[index] - record);
            std::memcpy(builder.bytes.data() + record + 8, &relative, 4);
        }
    const uint32_t counts[] = {0x00424454, 81, 1, TypeCount, MethodCount, TypeCount, MethodCount, static_cast<uint32_t>(strings.pool.size())};
    std::memcpy(builder.bytes.data() + database, counts, sizeof(counts));
    uint64_t at = database + 0x40;
    for (const auto region : {typesAt, typeDetailsAt, methodsAt, methodDetailsAt, pool, tail}) {
        const auto address = reinterpret_cast<uint64_t>(builder.bytes.data()) + region;
        std::memcpy(builder.bytes.data() + at, &address, 8);
        at += 8;
    }

    const type_database::Image image{builder.bytes.data(), Low, builder.bytes.size()};
    type_database::Reader<Host> reader(image, type_database::Words, type_database::Types);
    reader.Run();
    const uint32_t method = WantedType * MethodsPerType + 4;
    char code[32];
    std::snprintf(code, sizeof(code), " code 0x%llx ", static_cast<unsigned long long>(functions[method]));
    const auto* found = Line("method", "::set_ImageQualityRate");
    Check(found != nullptr, "the wanted method is not listed");
    Check(found != nullptr && found->find("RenderConfig|via.render") != std::string::npos, "the wanted method does not name its type");
    Check(found != nullptr && found->find(code) != std::string::npos, "the wanted method does not name its code");
    uint32_t listed = 0;
    for (const auto& line : lines)
        if (line.starts_with("method ") && line.find("RenderConfig|via.render::") != std::string::npos) ++listed;
    Check(listed == MethodsPerType, "the wanted type does not list all its methods");
    std::snprintf(code, sizeof(code), "code 0x%llx ", static_cast<unsigned long long>(functions[method]));
    Check(Line(code, "554889e5c5fa1147") != nullptr, "the code of the wanted method is missing");
    Check(Line("text", "engine/local_config.ini") != nullptr, "a text outside the database is missing");
    std::snprintf(code, sizeof(code), " of 0x%llx ", static_cast<unsigned long long>(plainText));
    Check(Line("use", code) != nullptr, "the use of a text outside the database is missing");
    Check(Line("code base ", form == Form::Relative ? "record field 8" : "image field 8") != nullptr, "the place of the code is wrong");
}

}

void RunCommands() {
    lines.clear();
    std::vector<uint8_t> bytes(0x9000, 0);
    uint32_t object[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const auto place = reinterpret_cast<uint64_t>(object);
    std::memcpy(bytes.data() + 0x5000, &place, sizeof(place));
    const int32_t distance = 0x5000 - (0x6003 + 4);
    std::memcpy(bytes.data() + 0x6000, "\x48\x8b\x05", 3);
    std::memcpy(bytes.data() + 0x6003, &distance, sizeof(distance));
    std::memcpy(bytes.data() + 0x7000, "app.RenderScaleSetting", 23);
    const type_database::Image image{bytes.data(), Low, bytes.size()};
    type_database::Commands<Host> commands(image);
    commands.Run("show 0x5000 0x8 : 8; uses 0x5000;set 0x5000 0xc = 0x3f000000 ; words RenderScale; what 1; show 0x5008 0 : 4; after 2");
    Check(Line("memory", " 0300000004000000") != nullptr, "a pointer path shows the wrong memory");
    Check(Line("use 0x6003 of 0x5000", "488b05") != nullptr, "a use is missing");
    Check(object[3] == 0x3f000000 && Line("set", " from 0x4 to 0x3f000000") != nullptr, "a value was not set");
    Check(Line("text 0x7000", "app.RenderScaleSetting") != nullptr, "a given word was not found");
    Check(Line("not understood: what 1", "") != nullptr, "an unknown command was accepted");
    Check(Line("unreadable 0x0", "") != nullptr, "a broken path was followed");
    Host::waitedFor = object + 5;
    Host::waits = 0;
    commands.Run("keep 0x5000 0x14 = 9");
    Host::waitedFor = nullptr;
    Check(Line("set again", " from 0x7") != nullptr, "a kept value was not set again");
}

int main(int argc, char**) {
    Run(Form::Offset, false);
    Run(Form::Relative, true);
    if (argc > 1)
        for (const auto& line : lines) std::puts(line.c_str());
    RunCommands();
    if (failures != 0) return 1;
    std::puts("ok type database");
    return 0;
}
