#include "ShaderCompile.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Object {
    std::string kind;
    std::string text;
    std::map<std::string, std::int64_t> values;
    int references = 1;
};

struct Block {
    void* type;
    int flags;
    int reserved;
    const void* invoke;
    const void* size;
    std::vector<std::string>* results;
};

std::string output;
int crashes = 0;
bool lastWayWorks = true;
std::string errorText = "Compilation failed due to an interrupted connection: XPC_ERROR_CONNECTION_INTERRUPTED. This error occurred after multiple retries.";
int blocks = 0;
int sleeps = 0;
std::uint64_t clockNow = 0;
std::map<std::string, const void*> methods;
Object device{"device", "", {}};
Object* options = nullptr;

Object* Make(const std::string& kind, const std::string& text) {
    return new Object{kind, text, {}};
}

std::uintptr_t Send(void* target, void* selector, std::uintptr_t first, std::uintptr_t) {
    auto* const object = static_cast<Object*>(target);
    const std::string name = static_cast<const char*>(selector);
    const auto pointer = [](auto* value) { return reinterpret_cast<std::uintptr_t>(value); };
    if (name == "copy" && object->kind == "text") return ++object->references, pointer(object);
    if (name == "copy") return pointer(new Object{object->kind, object->text, object->values});
    if (name == "release") return --object->references, 0;
    if (name == "UTF8String") return pointer(object->text.c_str());
    if (name == "localizedDescription") return pointer(Make("text", object->text));
    if (name == "lengthOfBytesUsingEncoding:") return object->text.size();
    if (name == "dataUsingEncoding:") return pointer(Make("data", object->text));
    if (name == "compressedDataUsingAlgorithm:error:") return first == 3 ? pointer(Make("data", "z" + object->text)) : 0;
    if (name == "base64EncodedStringWithOptions:") return pointer(Make("text", "b" + object->text));
    if (name == "mathMode" || name == "languageVersion") return static_cast<std::uintptr_t>(object->values[name]);
    if (name.starts_with("set")) return object->values[name] = static_cast<std::int64_t>(first), 0;
    std::printf("unexpected message %s\n", name.c_str());
    std::exit(1);
}

void* Selector(const char* name) { return const_cast<char*>(name); }
void* Push() { return &output; }
void Pop(void*) {}
void* CopyBlock(const void* block) { return ++blocks, const_cast<void*>(block); }
void ReleaseBlock(const void*) { --blocks; }
void* ClassOf(void* object) { return object; }
void* Method(void*, void* selector) { return selector; }
const void* Implementation(void* method) { return methods[static_cast<const char*>(method)]; }
const void* Replace(void* method, const void* value) { return std::exchange(methods[static_cast<const char*>(method)], value); }
void* CreateDevice() { return &device; }

void Compile(void*, void*, void* source, void* given, void* handler) {
    options = static_cast<Object*>(given);
    const auto* const block = static_cast<const Block*>(handler);
    if ((block->flags >> 28 & 1) == 0 || block->type != &blocks) std::exit(1);
    const bool fails = crashes > 0 || !lastWayWorks;
    if (crashes > 0) --crashes;
    clockNow += 1500000000;
    Object* const error = fails ? Make("error", errorText) : nullptr;
    reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, fails ? nullptr : source, error);
}

void Render(void*, void*, void* descriptor, void* handler) {
    const auto* const block = static_cast<const Block*>(handler);
    reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, descriptor, descriptor != nullptr ? nullptr : Make("error", "no state"));
}

void Compute(void*, void*, void* descriptor, std::uint64_t, void* handler) {
    const auto* const block = static_cast<const Block*>(handler);
    reinterpret_cast<void (*)(const void*, void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, descriptor, handler, nullptr);
}

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Hex(std::uint64_t value) {
            char digits[32];
            std::snprintf(digits, sizeof(digits), " 0x%llx", static_cast<unsigned long long>(value));
            text += digits;
        }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };

    static void* Find(const char* name) {
        const std::map<std::string, void*> found{{"objc_msgSend", reinterpret_cast<void*>(Send)}, {"sel_registerName", reinterpret_cast<void*>(Selector)},
            {"objc_autoreleasePoolPush", reinterpret_cast<void*>(Push)}, {"objc_autoreleasePoolPop", reinterpret_cast<void*>(Pop)}, {"_Block_copy", reinterpret_cast<void*>(CopyBlock)},
            {"_Block_release", reinterpret_cast<void*>(ReleaseBlock)}, {"_NSConcreteGlobalBlock", &blocks}, {"object_getClass", reinterpret_cast<void*>(ClassOf)},
            {"class_getInstanceMethod", reinterpret_cast<void*>(Method)}, {"method_getImplementation", reinterpret_cast<void*>(Implementation)},
            {"method_setImplementation", reinterpret_cast<void*>(Replace)}, {"MTLCreateSystemDefaultDevice", reinterpret_cast<void*>(CreateDevice)}};
        const auto at = found.find(name);
        return at == found.end() ? nullptr : at->second;
    }
    static void* Allocate(std::size_t size) { return std::malloc(size); }
    static std::uint64_t Now() { return clockNow; }
    static std::uint64_t AvailableMegabytes() { return 2686; }
    static void Sleep(unsigned int) { ++sleeps; }
};

void TwoResults(const Block* block, void* value, void* error) {
    block->results->push_back(value != nullptr ? "made" : "error " + static_cast<Object*>(error)->text);
}

void ThreeResults(const Block* block, void* value, void* reflection, void* error) {
    block->results->push_back(value != nullptr && reflection != nullptr && error == nullptr ? "computed" : "wrong");
}

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

std::string CompileOnce(const std::string& text) {
    std::vector<std::string> results;
    output.clear();
    sleeps = 0;
    Object* const source = Make("text", text);
    Object given{"options", "", {{"mathMode", 0}, {"languageVersion", 0x40000}}};
    const Block block{nullptr, 0, 0, reinterpret_cast<const void*>(TwoResults), nullptr, &results};
    reinterpret_cast<void (*)(void*, void*, void*, void*, const void*)>(reinterpret_cast<std::uintptr_t>(methods["newLibraryWithSource:options:completionHandler:"]))(&device, Selector("newLibraryWithSource:options:completionHandler:"), source, &given, &block);
    if (source->references > 2) results.push_back("source kept");
    std::string joined;
    for (const auto& result : results) joined += result + ";";
    return joined;
}

bool Has(const std::string& part) { return output.find(part) != std::string::npos; }

}

int main() {
    methods = {{"newLibraryWithSource:options:completionHandler:", reinterpret_cast<const void*>(Compile)}, {"newRenderPipelineStateWithDescriptor:completionHandler:", reinterpret_cast<const void*>(Render)},
        {"newComputePipelineStateWithDescriptor:options:completionHandler:", reinterpret_cast<const void*>(Compute)}};
    bool passed = Expect("installed", stop_report::ShaderCompile<Host>::Install());
    passed = Expect("quiet when it works", CompileOnce("plain") == "made;" && output.empty() && blocks == 0) && passed;
    crashes = 2;
    const std::string text(2000, 'm');
    passed = Expect("retried for size", CompileOnce(text) == "made;" && sleeps == 2 && options->values["setOptimizationLevel:"] == 1 && !options->values.contains("setMathMode:") && blocks == 0 &&
        Has(" shader 2 failed, way first, ms 1500 source bytes 2000 math 0 language 0x40000 others underway 0 compiled before 1 available MB 2686\n") && Has(" shader error Compilation failed due to") &&
        Has(" shader source 2 deflate\n shader part 2 bzmmm") && Has(" shader source end 2\n") && Has(" shader 2 failed, way again,") && Has(" shader 2 compiled after all, way for size,")) && passed;
    crashes = 1;
    passed = Expect("useful way first", CompileOnce("next") == "made;" && sleeps == 1 && options->values["setOptimizationLevel:"] == 1 && !Has("way again")) && passed;
    lastWayWorks = false;
    passed = Expect("gives up with the error", CompileOnce("never") == "error " + errorText + ";" && sleeps == 4 && options->values["setMathMode:"] == 2 && options->values["setLanguageVersion:"] == 0x30002 && blocks == 0) && passed;
    errorText = "use of undeclared identifier";
    passed = Expect("a real error is not retried", CompileOnce("wrong") == "error " + errorText + ";" && sleeps == 0) && passed;
    std::vector<std::string> results;
    output.clear();
    const Block two{nullptr, 0, 0, reinterpret_cast<const void*>(TwoResults), nullptr, &results};
    const Block three{nullptr, 0, 0, reinterpret_cast<const void*>(ThreeResults), nullptr, &results};
    const auto render = reinterpret_cast<void (*)(void*, void*, void*, const void*)>(reinterpret_cast<std::uintptr_t>(methods["newRenderPipelineStateWithDescriptor:completionHandler:"]));
    const auto compute = reinterpret_cast<void (*)(void*, void*, void*, std::uint64_t, const void*)>(reinterpret_cast<std::uintptr_t>(methods["newComputePipelineStateWithDescriptor:options:completionHandler:"]));
    render(&device, nullptr, &device, &two);
    compute(&device, nullptr, &device, 0, &three);
    passed = Expect("quiet pipelines", results == std::vector<std::string>{"made", "computed"} && output.empty() && blocks == 0) && passed;
    render(&device, nullptr, nullptr, &two);
    passed = Expect("failed pipeline", results.back() == "error no state" && Has(" render pipeline failed, ms 0 ") && Has(" shader error no state\n") && Has(" deflate\n") && blocks == 0) && passed;
    std::puts(passed ? "ok shader compile" : "failed shader compile");
    return passed ? 0 : 1;
}
