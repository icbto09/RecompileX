#include "TypeDatabase.hpp"
#include "SceneSettings.hpp"
#include "RenderSwitches.hpp"
#include "TypeDatabaseNames.hpp"

#include <new>

#include "Commands.hpp"

#include <sys/uio.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

std::vector<std::string> lines;

struct Host {
    static void* Allocate(size_t size) { return std::malloc(size); }
    static void Release(void* memory) { std::free(memory); }
    static bool Read(uint64_t address, void* value, size_t size) {
        iovec to{value, size};
        iovec from{reinterpret_cast<void*>(address), size};
        return process_vm_readv(getpid(), &to, 1, &from, 1, 0) == static_cast<ssize_t>(size);
    }
    static bool Store(uint64_t address, const void* value, size_t size) {
        std::memcpy(reinterpret_cast<void*>(address), value, size);
        return true;
    }
    static inline std::set<uint64_t> functions;
    static inline const uint8_t* image = nullptr;
    static inline bool asked = true;
    static int Function(uint64_t address) { return asked && functions.contains(address - reinterpret_cast<uint64_t>(image)); }
    static inline uint32_t* waitedFor = nullptr;
    static inline int waits = 0;
    static inline std::atomic<bool> quiet{false};
    static inline uint32_t* chosen = nullptr;
    static inline uint32_t own = 0;
    static bool Wait(int) {
        if (chosen != nullptr) *chosen = own;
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
        void Write() {
            if (!quiet.load()) lines.push_back(text_);
            text_.clear();
        }
        static uint64_t Written() { return lines.size(); }

    private:
        std::string text_;
    };
};

constexpr uint64_t Low = 0x4000;
constexpr uint32_t TypeCount = 3001;
constexpr uint32_t MethodsPerType = 12;
constexpr uint32_t MethodCount = TypeCount * MethodsPerType + 5;
constexpr uint32_t ConfigType = 1234;
constexpr uint32_t RendererType = 77;
constexpr uint32_t GameType = 2222;
constexpr uint32_t UpscalerType = 2500;
constexpr uint32_t OutputType = 2600;
constexpr uint32_t RayTraceType = 2700;
constexpr uint32_t ManagerType = 2800;
constexpr uint32_t ComponentType = 2950;
constexpr uint32_t QualityType = 1300;
constexpr uint32_t ConfigBytes = 0x100;

struct Builder {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(Low + 0x4000, 0);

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

enum class Form { Plain, Unknown, Damaged };

struct Rows {
    std::vector<uint8_t> bytes;
    uint32_t stride;
    template <class T>
    void Put(uint32_t index, uint32_t field, T value) {
        const size_t at = size_t{index} * stride + field;
        if (bytes.size() < at + sizeof(value)) bytes.resize((size_t{index} + 1) * stride, 0);
        std::memcpy(bytes.data() + at, &value, sizeof(value));
    }
};

void Jump(Builder& builder, uint64_t at, uint64_t target) {
    const auto distance = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(at + 5));
    std::memcpy(builder.bytes.data() + at + 1, &distance, 4);
}

uint64_t Function(Builder& builder, std::vector<uint8_t> code) {
    while (code.size() % 16 != 0 || code.back() != 0xcc) code.push_back(0xcc);
    return builder.Place(code.data(), code.size());
}

void Run(Form form) {
    lines.clear();
    Host::functions.clear();
    Host::asked = form != Form::Unknown;
    Builder builder;
    Strings strings;
    builder.Place("\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc", 16);
    std::vector<uint64_t> functions;
    for (uint32_t index = 0; index < MethodCount; ++index) {
        std::vector<uint8_t> code{0x55, 0x48, 0x89, 0xe5, 0xc5, 0xfa, 0x11, 0x47, static_cast<uint8_t>(index), 0x5d, 0xc3};
        code.resize(code.size() + index * 7 % 23 * 16, 0x66);
        functions.push_back(Function(builder, code));
    }
    const auto inner = Function(builder, {0x55, 0x48, 0x89, 0xe5, 0xc5, 0xfa, 0x10, 0x47, 0x48, 0x5d, 0xc3});
    const auto rate = ConfigType * MethodsPerType + 3;
    const auto setRate = ConfigType * MethodsPerType + 4;
    const auto apply = GameType * MethodsPerType + 1;
    const auto config = RendererType * MethodsPerType + 2;
    functions[rate] = Function(builder, {0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0xf7, 0x5d, 0xe9, 0, 0, 0, 0});
    Jump(builder, functions[rate] + 8, inner);
    functions[apply] = Function(builder, {0x55, 0x48, 0x89, 0xe5, 0xe8, 0, 0, 0, 0, 0x5d, 0xc3});
    Jump(builder, functions[apply] + 4, functions[setRate]);
    functions[config] = Function(builder, {0x55, 0x48, 0x89, 0xe5, 0x48, 0x8b, 0x86, 0x20, 0x01, 0, 0, 0x5d, 0xc3});
    const auto instance = Function(builder, {0x55, 0x48, 0x89, 0xe5, 0x48, 0x8b, 0x05, 0, 0, 0, 0, 0x48, 0x89, 0x06, 0x5d, 0xc3});
    std::map<uint32_t, std::string> names{{rate, "get_ImageQualityRate"}, {setRate, "set_ImageQualityRate"}, {config, "get_RenderConfig"}, {apply, "applyGraphics"}};
    std::vector<std::pair<uint64_t, uint32_t>> globals;
    const auto getter = [&](uint32_t type, uint32_t place, const char* name, std::vector<uint8_t> code, uint32_t whichGlobal) {
        const uint32_t method = type * MethodsPerType + place;
        names[method] = name;
        const bool readsGlobal = code[0] == 0x48 && code[1] == 0x8b;
        functions[method] = Function(builder, std::move(code));
        if (readsGlobal) globals.push_back({functions[method] + 3, whichGlobal});
    };
    getter(RendererType, 3, "get_ImageQualityRate", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0xc5, 0xfa, 0x10, 0x80, 0xa0, 0x02, 0, 0, 0xc3}, 0);
    getter(RendererType, 2, "get_RenderConfig", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0x48, 0x8b, 0x80, 0x20, 0x01, 0, 0, 0xc3}, 0);
    getter(UpscalerType, 1, "get_UpscalingQuality", {0x48, 0x8b, 0x3d, 0, 0, 0, 0, 0xeb, 0x01, 0xcc, 0x48, 0x8b, 0x47, 0x08, 0x48, 0x8b, 0x00, 0x8b, 0x40, 0x10, 0xc3}, 1);
    getter(UpscalerType, 2, "get_UpscalingQualityCount", {0x48, 0x8b, 0x3d, 0, 0, 0, 0, 0x48, 0x8b, 0x47, 0x08, 0x48, 0x8b, 0x00, 0x8b, 0x40, 0x20, 0xc3}, 1);
    getter(UpscalerType, 3, "get_EnableUpscaling", {0x48, 0x8b, 0x3d, 0, 0, 0, 0, 0x48, 0x8b, 0x47, 0x08, 0x8a, 0x40, 0x0c, 0xc3}, 1);
    getter(OutputType, 1, "get_ImageQuality", {0xc5, 0xfa, 0x10, 0x46, 0x68, 0xc3}, 0);
    getter(ComponentType, 1, "get_Enabled", {0xf6, 0x46, 0x30, 0x01, 0x0f, 0x95, 0xc0, 0xc3}, 0);
    getter(ConfigType, 5, "get_BloomEnable", {0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0xf7, 0x0f, 0xb6, 0x87, 0xd9, 0, 0, 0, 0x5d, 0xc3}, 0);
    getter(ConfigType, 6, "get_GodRayEnable", {0x8a, 0x86, 0xda, 0, 0, 0, 0xc3}, 0);
    getter(ManagerType, 1, "get_MainView", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0x48, 0x8b, 0x80, 0x88, 0, 0, 0, 0xc3}, 2);
    getter(ManagerType, 2, "get_MainScene", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0x48, 0x8b, 0x80, 0x90, 0, 0, 0, 0xc3}, 2);
    const auto quality = Function(builder, {0x8b, 0x47, 0x54, 0xc3});
    const auto meshQuality = ConfigType * MethodsPerType + 7;
    getter(ConfigType, 7, "get_MeshQuality", {0x48, 0x89, 0xf7, 0xe9, 0, 0, 0, 0}, 0);
    Jump(builder, functions[meshQuality] + 3, quality);
    getter(ConfigType, 8, "get_StreamingMeshMinimumLOD", {0x8a, 0x46, 0x60, 0xc3}, 0);
    getter(ConfigType, 9, "get_StreamingTextureLoadLevelBias", {0x8b, 0x46, 0x64, 0xc3}, 0);
    getter(ConfigType, 10, "get_RayTracingGIEnable", {0x8a, 0x86, 0xf4, 0, 0, 0, 0xc3}, 0);
    getter(ConfigType, 11, "get_TextureQuality", {0x8b, 0x46, 0x68, 0xc3}, 0);
    getter(RendererType, 4, "get_StreamingResidentTextureTargetSize", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0x8b, 0x80, 0x00, 0x03, 0, 0, 0xc3}, 0);
    getter(RendererType, 5, "get_SmallObjectCullingRatio", {0x48, 0x8b, 0x05, 0, 0, 0, 0, 0xc5, 0xfa, 0x10, 0x80, 0x04, 0x03, 0, 0, 0xc3}, 0);
    const auto scaleFunction = Function(builder, {0x8b, 0x47, 0x0c, 0xff, 0xc8, 0x48, 0x8d, 0x0d, 0, 0, 0, 0, 0xc5, 0xfa, 0x10, 0x04, 0x81, 0xc3});
    const float scales[] = {0.77f, 0.67f, 0.5f, 0.4f, 1.0f};
    const auto scalesAt = builder.Place(scales, sizeof(scales));
    const auto toScales = static_cast<int32_t>(static_cast<int64_t>(scalesAt) - static_cast<int64_t>(scaleFunction + 12));
    std::memcpy(builder.bytes.data() + scaleFunction + 8, &toScales, 4);
    Host::functions.insert(scaleFunction);
    for (const auto function : functions) Host::functions.insert(function);
    Host::functions.insert(inner);
    Host::functions.insert(instance);

    Rows types{{}, 80}, typeDetails{{}, 48}, methods{{}, 12}, methodDetails{{}, 12}, fields{{}, 8}, fieldDetails{{}, 12}, parameters{{}, 12}, data{{}, 4}, constants{{}, 4};
    const int64_t codeBase = static_cast<int64_t>(functions[500]);
    parameters.Put(1, 8, ConfigType | 0x80000u);
    parameters.Put(2, 8, uint32_t{5});
    parameters.Put(3, 8, QualityType | 0x80000u);
    data.Put(0, 0, uint32_t{0});
    for (const uint32_t word : {1u, 1u, 2u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}) data.Put(static_cast<uint32_t>(data.bytes.size() / 4), 0, word);
    const auto qualityList = static_cast<uint32_t>(data.bytes.size());
    for (const uint32_t word : {0u, 3u, 0u, 0u, 0u, 0u, 0u, 0u, 4u, 0u, 5u}) data.Put(static_cast<uint32_t>(data.bytes.size() / 4), 0, word);
    constexpr uint32_t ConstantCount = 1400;
    constexpr uint32_t LowestConstant = 1 + (5u << 6) + (1u << 10);
    constexpr uint32_t HighestConstant = 2;
    constexpr uint32_t NoneConstant = 3;
    constants.Put(ConstantCount - 1, 0, int32_t{-1});
    constants.Put(LowestConstant, 0, qualityList + 32);
    constants.Put(HighestConstant, 0, qualityList + 36);
    constants.Put(NoneConstant, 0, qualityList + 40);
    for (uint32_t type = 0; type < TypeCount; ++type) {
        const uint32_t detail = (type * 7) % TypeCount;
        const char* const known = type == ConfigType ? "RenderConfig" : type == RendererType ? "Renderer" : type == UpscalerType ? "UpscalingInterface" : type == OutputType ? "RenderOutput" : type == RayTraceType ? "ExperimentalRayTrace" : type == ManagerType ? "SceneManager" : nullptr;
        const uint64_t name = strings.Add(known != nullptr ? known : "Type" + std::to_string(type));
        const uint64_t space = strings.Add(type == ManagerType ? "via" : known != nullptr ? "via.render" : type % 3 == 1 ? "app.test" : "System.Test");
        typeDetails.Put(detail, 0, name | space << 28 | uint64_t{5} << 56);
        types.Put(type, 0, type | uint64_t{type == RayTraceType ? ComponentType : type / 10} << 19 | (type == GameType ? uint64_t{GameType - 1} << 38 : 0) | uint64_t{9} << 57);
        types.Put(type, 8, uint64_t{0x3fffffffff} | uint64_t{detail} << 38 | uint64_t{3} << 56);
        types.Put(type, 0x14, type == ConfigType ? ConfigBytes : type == OutputType ? 0x80u : 0x40u);
    }
    for (uint32_t index = 1; index < MethodCount; ++index) {
        const uint32_t detail = (index * 11) % MethodCount;
        const uint32_t type = index / MethodsPerType % TypeCount;
        const std::string name = names.contains(index) ? names[index] : "run" + std::to_string(index % 97);
        methodDetails.Put(detail, 0, 0xabc00000u + index);
        methodDetails.Put(detail, 8, strings.Add(name) | 0xa0000000u);
        const uint32_t list = index == config ? 4u : index == meshQuality ? qualityList : 28u;
        methods.Put(index, 0, type | list << 19);
        methods.Put(index, 4, detail | list >> 13 << 19);
        methods.Put(index, 8, static_cast<int32_t>(static_cast<int64_t>(functions[index]) - codeBase));
    }
    fields.Put(3, 0, ConfigType | uint64_t{2} << 19 | uint64_t{5} << 38);
    fieldDetails.Put(2, 4, 0x48u | 0xfc000000u);
    fieldDetails.Put(2, 8, strings.Add("_ImageQualityRate") | 0x70000000u);
    const std::pair<const char*, uint32_t> qualities[] = {{"HIGHEST", HighestConstant}, {"LOW_EST", LowestConstant}, {"value__", 0u}, {"NONE", NoneConstant}};
    for (uint32_t index = 0; index < 4; ++index) {
        const auto& [name, constant] = qualities[index];
        fields.Put(4 + index, 0, QualityType | uint64_t{3 + index} << 19 | uint64_t{QualityType} << 38 | uint64_t{constant >> 10} << 57);
        fieldDetails.Put(3 + index, 4, constant << 26);
        fieldDetails.Put(3 + index, 8, strings.Add(name) | (constant >> 6) << 28);
    }

    const auto pool = builder.Place(strings.pool.data(), strings.pool.size());
    const auto database = builder.Place(std::vector<uint8_t>(0x180, 0).data(), 0x180);
    const auto place = [&](const Rows& rows) { return builder.Place(rows.bytes.data(), rows.bytes.size()); };
    const auto typesAt = place(types);
    const auto parametersAt = place(parameters);
    const std::pair<uint32_t, uint64_t> tables[] = {{0x68, typesAt}, {0x70, place(typeDetails)}, {0x78, place(methods)}, {0x80, place(methodDetails)}, {0x88, place(fields)},
        {0x90, place(fieldDetails)}, {0xb0, parametersAt}, {0xc0, place(constants)}, {0xd8, pool}, {0xe0, place(data)}};
    const auto global = builder.Place(std::vector<uint8_t>(64, 0).data(), 64);
    const auto table = builder.Place(std::vector<uint8_t>(0x400, 0).data(), 0x400);
    builder.bytes.resize(builder.bytes.size() + 0x1000);
    auto* const bytes = builder.bytes.data();
    const auto distance = static_cast<int32_t>(static_cast<int64_t>(global) - static_cast<int64_t>(instance + 11));
    std::memcpy(bytes + instance + 7, &distance, 4);
    for (const auto& [at, whichGlobal] : globals) {
        const auto toGlobal = static_cast<int32_t>(static_cast<int64_t>(global + whichGlobal * 8) - static_cast<int64_t>(at + 4));
        std::memcpy(bytes + at, &toGlobal, 4);
    }
    const std::pair<uint32_t, uint32_t> counts[] = {{0, 0x00424454}, {4, 83}, {8, TypeCount}, {0x14, MethodCount}, {0x18, 8}, {0x1c, TypeCount}, {0x20, 7}, {0x24, MethodCount}, {0x34, 4}, {0x3c, ConstantCount},
        {0x58, static_cast<uint32_t>(strings.pool.size())}, {0x5c, static_cast<uint32_t>(data.bytes.size())}};
    for (const auto& [field, value] : counts) std::memcpy(bytes + database + field, &value, 4);
    const auto put = [&](uint64_t at, uint64_t value) { std::memcpy(bytes + at, &value, 8); };
    const auto address = [&](uint64_t offset) { return reinterpret_cast<uint64_t>(bytes) + offset; };
    for (const auto& [field, at] : tables) put(database + field, address(at));

    std::vector<uint64_t> info(4, 0), object(ConfigBytes / 8, 0), renderer(0x8000 / 8, 0), typeObject(16, 0);
    object[0] = reinterpret_cast<uint64_t>(info.data());
    object[9] = 0x3f800000;
    std::vector<uint64_t> upscaler(4, 0), state(4, 0), choice(16, 0), choices(64, 0);
    upscaler[1] = reinterpret_cast<uint64_t>(state.data());
    state[0] = reinterpret_cast<uint64_t>(choice.data());
    state[1] = 3 | uint64_t{1} << 32;
    choice[2] = 3;
    choice[3] = reinterpret_cast<uint64_t>(choices.data());
    choice[4] = 5;
    object[0xf0 / 8] = uint64_t{0x01010101} << 32;
    const float scale = 1.0f;
    std::memcpy(reinterpret_cast<uint8_t*>(renderer.data()) + 0x2a0, &scale, sizeof(scale));
    put(global + 8, reinterpret_cast<uint64_t>(upscaler.data()));
    put(table, address(instance));
    renderer[0] = address(table);
    renderer[0x120 / 8] = reinterpret_cast<uint64_t>(object.data());
    typeObject[0] = address(table);
    put(global, reinterpret_cast<uint64_t>(renderer.data()));
    put(typesAt + RendererType * 80 + 0x38, reinterpret_cast<uint64_t>(typeObject.data()));
    if (form == Form::Plain) put(typesAt + ConfigType * 80 + 0x40, reinterpret_cast<uint64_t>(info.data()));

    const type_database::Image image{bytes, Low, builder.bytes.size()};
    Host::image = bytes;
    if (form == Form::Damaged) {
        std::mt19937 random(7);
        for (int round = 0; round < 40; ++round) {
            auto copy = builder.bytes;
            for (int change = 0; change < 4000; ++change) copy[parametersAt - 4000 + random() % (copy.size() - parametersAt - 0x1400)] = static_cast<uint8_t>(random());
            const uint64_t own = reinterpret_cast<uint64_t>(copy.data());
            for (const auto& [field, at] : tables) {
                const uint64_t moved = own + at;
                std::memcpy(copy.data() + database + field, &moved, 8);
            }
            std::memset(copy.data() + global, 0, 64);
            std::memset(copy.data() + typesAt + RendererType * 80 + 0x38, 0, 8);
            type_database::Reader<Host> reader({copy.data(), Low, copy.size()}, type_database::Words, type_database::Types);
            reader.Run();
            type_database::DetailSettings<Host> detail({copy.data(), Low, copy.size()}, reader, nullptr);
            detail.Show();
            lines.clear();
        }
        return;
    }
    type_database::Reader<Host> reader(image, type_database::Words, type_database::Types);
    Check(reader.Run(), "the database was not read");
    char text[64];
    const auto hex = [&](const char* before, uint64_t value) {
        std::snprintf(text, sizeof(text), "%s 0x%llx ", before, static_cast<unsigned long long>(value));
        return std::string(text);
    };
    Check(Line("code base", form == Form::Unknown ? "unknown to the host" : " functions 96 of 96") != nullptr, "the code base is wrong");
    Check(Line("type 1234 via.render.RenderConfig parent", " size 0x100") != nullptr, "a wanted type is missing");
    Check(Line("method", "via.render.RenderConfig::set_ImageQualityRate():none" + hex(" code", functions[setRate])) != nullptr, "the setter or its code is wrong");
    Check(Line("method", "via.render.RenderConfig::get_ImageQualityRate") != nullptr && Line("method", "RenderConfig::get_ImageQualityRate")->find(" reads object 0x48 bytes 4") != std::string::npos, "the getter's field is wrong");
    Check(Line("method", "via.render.Renderer::get_RenderConfig(System.Test.Type5):via.render.RenderConfig") != nullptr, "the parameters of a method are wrong");
    Check(Line("field via.render.RenderConfig::_ImageQualityRate at 0x48 type System.Test.Type5", "") != nullptr, "a field is missing");
    uint32_t listed = 0;
    for (const auto& line : lines)
        if (line.starts_with("method ") && line.find(" via.render.RenderConfig::") != std::string::npos) ++listed;
    Check(listed == MethodsPerType, "the wanted type does not list all its methods");
    Check(Line(hex("code", functions[setRate]) + "via.render.RenderConfig::set_ImageQualityRate", "554889e5c5fa1147") != nullptr, "the code of the wanted method is missing");
    Check(Line(hex("code", inner), "c5fa104748") != nullptr, "the code of a called function is missing");
    Check(Line(hex("call at", functions[apply] + 4), "app.test.Type2221.Type2222::applyGraphics to") != nullptr, "the caller of the setter is missing");
    lines.clear();
    reader.Live();
    Check(Line("object at", hex(" from image", global)) != nullptr, "the renderer was not found");
    Check(Line("object", form == Form::Plain ? " holds at 0x120 via.render.RenderConfig" : " holds at 0x120 perhaps via.render.RenderConfig") != nullptr, "the configuration was not found");
    Check(Line("memory", " at 0x40 00000000000000000000803f") != nullptr, "the configuration is not shown");
    lines.clear();
    const auto addressOf = [](const std::vector<uint64_t>& thing) { return reinterpret_cast<uint64_t>(thing.data()); };
    std::vector<uint64_t> scaler(16, 0);
    const auto scalerTable = table + 64;
    choice[7] = addressOf(scaler);
    scaler[0] = address(scalerTable);
    put(scalerTable + 0x120, address(scaleFunction));
    using Settings = type_database::SceneSettings<Host>;
    Check(Settings::Scale("0.33") == 1.0f / 3.0f && Settings::Scale("0.25") == 0.25f && Settings::Scale(".5") == 0.5f && Settings::Scale("1") == 1.0f, "a scale was not read");
    Check(Settings::Scale(nullptr) == 0 && Settings::Scale("") == 0 && Settings::Scale("half") == 0 && Settings::Scale("0.1") == 0 && Settings::Scale("2") == 0 && Settings::Scale("0.2.5") == 0, "a wrong scale was accepted");
    const auto entry = [&](uint32_t index) {
        float value = 0;
        std::memcpy(&value, bytes + scalesAt + index * 4, sizeof(value));
        return value;
    };
    const auto own = [&] { return entry(0) == 0.77f && entry(1) == 0.67f && entry(2) == 0.5f && entry(3) == 0.4f && entry(4) == 1.0f; };
    object[0xd8 / 8] = 0xff00ff0101ffu;
    Settings settings(image, reader);
    Check(settings.Known(), "the settings were not found");
    settings.Show();
    Check(Line("upscaler enabled 0x1 quality 0x3 effects", "") != nullptr, "the settings are not shown");
    Host::waits = -1000;
    Check(settings.Apply(1.0f, true) && own() && object[0xd8 / 8] == 0xff00ff0101ffu && Line("picture scale", "") == nullptr && Line("upscaler quality", "") == nullptr, "the game's own settings were touched");
    Host::chosen = reinterpret_cast<uint32_t*>(&choice[2]);
    Host::own = 3;
    Check(settings.Apply(0.25f, true) && entry(2) == 0.25f && entry(1) == 0.67f && choice[2] == 3, "the picture was not made smaller");
    Check(Line("picture scale of quality 3 from 0x3f000000 to 0x3e800000", "") != nullptr && Line("upscaler quality 3 chosen again after ms 20", "") != nullptr, "the upscaler did not choose its quality again at once");
    lines.clear();
    Check(settings.Apply(0.25f, true) && lines.empty(), "a setting that is in place was applied again");
    choice[2] = 2;
    Host::own = 2;
    Check(settings.Apply(0.25f, true) && entry(1) == 0.25f && entry(2) == 0.5f && choice[2] == 2, "another quality did not get the scale");
    Host::chosen = nullptr;
    Check(settings.Apply(0.25f, false) && object[0xd8 / 8] == 0xff00ff0000ffu, "the effects were not turned off");
    object[0xd8 / 8] |= 0x0100u;
    Check(settings.Apply(1.0f, false) && own() && choice[2] == 2 && object[0xd8 / 8] == 0xff00ff0000ffu, "the picture did not get its own size back while the effects stay off");
    Check(settings.Apply(1.0f, true) && object[0xd8 / 8] == 0xff00ff0101ffu, "the effects were not turned on again");
    Check(settings.Apply(0.7f, true) && own(), "the picture was made larger");
    state[1] = 3;
    Check(!settings.Apply(0.25f, true) && own(), "a game without its upscaler was changed");
    state[1] = 3 | uint64_t{1} << 32;
    choice[2] = 3;
    lines.clear();
    using Detail = type_database::DetailSettings<Host>;
    const auto inConfig = [&](uint32_t at) { return reinterpret_cast<uint8_t*>(object.data()) + at; };
    const auto inRenderer = [&](uint32_t at) { return reinterpret_cast<uint8_t*>(renderer.data()) + at; };
    const auto word = [](const uint8_t* at) {
        uint32_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        return value;
    };
    const auto set = [](uint8_t* at, auto value) { std::memcpy(at, &value, sizeof(value)); };
    const auto detailOwn = [&] {
        set(inConfig(0x54), uint32_t{0});
        set(inConfig(0x60), 0xaabbcc00u);
        set(inConfig(0x64), uint32_t{0});
        set(inRenderer(0x300), int32_t{3001});
        set(inRenderer(0x304), 0.5f);
        object[0xf0 / 8] = uint64_t{0x01010101} << 32;
    };
    const auto isOwn = [&] { return word(inConfig(0x54)) == 0 && word(inConfig(0x60)) == 0xaabbcc00u && word(inConfig(0x64)) == 0 && word(inRenderer(0x300)) == 3001 && word(inRenderer(0x304)) == 0x3f000000u && object[0xf0 / 8] == uint64_t{0x01010101} << 32; };
    const auto isLow = [&] { return word(inConfig(0x54)) == 4 && word(inConfig(0x60)) == 0xaabbcc01u && word(inConfig(0x64)) == 2 && word(inRenderer(0x300)) == 1500 && word(inRenderer(0x304)) == 0x40000000u && object[0xf0 / 8] == uint64_t{0x01010100} << 32; };
    detailOwn();
    {
        Detail detail(image, reader, nullptr);
        Check(detail.Known() && Line("detail TextureQuality has no lowest among", "") != nullptr && Line("detail ShadowQuality not found", "") != nullptr && Line("detail rule", "") == nullptr, "the detail settings were not looked up");
        detail.Show();
        Check(Line("detail MeshQuality 0x0, low 0x4 of HIGHEST 0x0 LOW_EST 0x4 NONE 0x5", "") != nullptr, "the names of a quality were not read");
        Check(Line("detail SmallObjectCullingRatio 0x3f000000 real, low 0x40000000", "") != nullptr && Line("detail StreamingResidentTextureTargetSize 0xbb9, low 0x5dc", "") != nullptr && isOwn(), "the detail settings are not shown");
        Check(detail.Apply(false) && isOwn(), "the game's own detail was touched");
        set(inConfig(0x54), uint32_t{5});
        Check(detail.Apply(true) && word(inConfig(0x54)) == 5 && detail.Apply(false), "a quality that was off was turned on by low detail");
        detailOwn();
        lines.clear();
        Check(detail.Apply(true) && isLow() && lines.size() == 6 && Line("detail MeshQuality from 0x0 to 0x4", "") != nullptr, "the detail was not lowered");
        lines.clear();
        Check(detail.Apply(true) && isLow() && lines.empty(), "a low detail that is in place was applied again");
        set(inConfig(0x64), uint32_t{1});
        for (int round = 0; round < 5; ++round) {
            set(inConfig(0x54), uint32_t{1});
            Check(detail.Apply(true) && isLow(), "the game took its detail back");
        }
        Check(lines.size() == 4 && Line("detail MeshQuality from 0x1 to 0x4 again", "") != nullptr, "rewritten details are told too often");
        set(inRenderer(0x300), int32_t{9});
        Check(detail.Apply(false) && word(inConfig(0x54)) == 1 && word(inConfig(0x64)) == 1 && word(inRenderer(0x300)) == 9 && word(inRenderer(0x304)) == 0x3f000000u && word(inConfig(0x60)) == 0xaabbcc00u, "the game's own detail did not come back");
        Check(Line("detail MeshQuality back to 0x1, rewritten by the game 5 times", "") != nullptr, "rewritten details are not counted");
        detailOwn();
        put(global, 0);
        Check(!detail.Apply(true), "detail was lowered without a renderer");
        put(global, reinterpret_cast<uint64_t>(renderer.data()));
        lines.clear();
    }
    {
        Detail detail(image, reader, " MeshQuality- ; StreamingTextureLoadLevelBias>3;RenderConfig.StreamingMeshMinimumLOD=300;StreamingMeshMinimumLOD-;Renderer.SmallObjectCullingRatio+0.25;SmallObjectCullingRatio-;StreamingResidentTextureTargetSize*-1;Nothing;RayTracingGIEnable!0;MeshQuality==2;TextureQuality=high");
        Check(detail.Apply(true) && word(inConfig(0x54)) == 0 && word(inConfig(0x64)) == 3 && word(inConfig(0x60)) == 0xaabbccffu && word(inRenderer(0x304)) == 0x3f400000u && word(inRenderer(0x300)) == static_cast<uint32_t>(-3001), "the changed rules were not used");
        Check(Line("detail rule not understood: Nothing", "") != nullptr && Line("detail rule not understood: RayTracingGIEnable", "") != nullptr && Line("detail rule not understood: MeshQuality", "") != nullptr && Line("detail TextureQuality has no high", "") != nullptr, "wrong rules were not reported");
        Check(detail.Apply(false) && isOwn(), "the changed rules were not undone");
        set(inRenderer(0x300), int32_t{-1});
        Check(Detail(image, reader, nullptr).Apply(true) && word(inRenderer(0x300)) == 0xffffffffu, "a size that means no limit was changed");
        detailOwn();
        lines.clear();
    }
    if (form == Form::Plain) {
        Host::quiet = true;
        auto* const switches = new rx::player::RenderSwitches<Host>();
        const auto soon = [](const auto& done) {
            for (int round = 0; round < 2000 && !done(); ++round) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return done();
        };
        const auto scaleNow = [&] { return __atomic_load_n(reinterpret_cast<const uint32_t*>(bytes + scalesAt + 8), __ATOMIC_ACQUIRE); };
        const auto effectsNow = [&] { return __atomic_load_n(&object[0xd8 / 8], __ATOMIC_ACQUIRE); };
        Check(!switches->Offered() && !switches->SmallPicture() && switches->Effects(), "the switches start in the wrong place");
        switches->Start(image, 0, "StreamingTextureLoadLevelBias>5", std::chrono::milliseconds(1), std::chrono::milliseconds(5));
        Check(switches->Offered() && switches->DetailOffered() && !switches->LowDetail(), "the switches are not offered");
        const auto biasNow = [&] { return __atomic_load_n(reinterpret_cast<const uint32_t*>(inConfig(0x64)), __ATOMIC_ACQUIRE); };
        switches->SetLowDetail(true);
        Check(soon([&] { return biasNow() == 5; }), "the switch did not lower the detail");
        __atomic_store_n(reinterpret_cast<uint32_t*>(inConfig(0x64)), 1u, __ATOMIC_RELEASE);
        Check(soon([&] { return biasNow() == 5; }), "the detail came back");
        switches->SetLowDetail(false);
        Check(soon([&] { return biasNow() == 1; }), "the switch did not put the detail back");
        switches->SetSmallPicture(true);
        Check(soon([&] { return scaleNow() == 0x3e800000u; }), "the switch did not make the picture smaller");
        switches->SetEffects(false);
        Check(soon([&] { return effectsNow() == 0xff00ff0000ffu; }), "the switch did not turn the effects off");
        __atomic_store_n(&object[0xd8 / 8], 0xff00ff0101ffu, __ATOMIC_RELEASE);
        Check(soon([&] { return effectsNow() == 0xff00ff0000ffu; }), "the effects came back");
        switches->SetSmallPicture(false);
        switches->SetEffects(true);
        Check(soon([&] { return scaleNow() == 0x3f000000u && effectsNow() == 0xff00ff0101ffu; }) && switches->Offered(), "the switches did not put the game's own settings back");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        static std::vector<uint8_t> nothing(0x9000, 0);
        auto* const unknown = new rx::player::RenderSwitches<Host>();
        unknown->Start(type_database::Image{nothing.data(), Low, nothing.size()}, 0, nullptr, std::chrono::milliseconds(1), std::chrono::milliseconds(5));
        Check(soon([&] { return !unknown->Offered() && !unknown->DetailOffered(); }), "the switches are offered for an unknown game");
        Host::quiet = false;
    }
    Host::waits = 0;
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
    const type_database::Image image{bytes.data(), Low, bytes.size()};
    type_database::Commands<Host> commands(image);
    commands.Run("show 0x5000 0x8 : 8; uses 0x5000;set 0x5000 0xc = 0x3f000000 ; words RenderScale; what 1; show 0x5008 0 : 4; after 2");
    Check(Line("memory", " 0300000004000000") != nullptr, "a pointer path shows the wrong memory");
    Check(Line("use 0x6003 of 0x5000", "488b05") != nullptr, "a use is missing");
    Check(object[3] == 0x3f000000 && Line("set", " from 0x4 to 0x3f000000") != nullptr, "a value was not set");
    Check(Line("no database", "") != nullptr, "a missing database was not reported");
    Check(Line("not understood: what 1", "") != nullptr, "an unknown command was accepted");
    Check(Line("unreadable 0x0", "") != nullptr, "a broken path was followed");
    Host::waitedFor = object + 5;
    Host::waits = 0;
    commands.Run("keep 0x5000 0x14 = 9");
    Host::waitedFor = nullptr;
    Check(Line("set again", " from 0x7") != nullptr, "a kept value was not set again");
}

int main(int argc, char**) {
    Run(Form::Damaged);
    Run(Form::Unknown);
    Run(Form::Plain);
    if (argc > 1)
        for (const auto& line : lines) std::puts(line.c_str());
    RunCommands();
    if (failures != 0) return 1;
    std::puts("ok type database");
    return 0;
}
