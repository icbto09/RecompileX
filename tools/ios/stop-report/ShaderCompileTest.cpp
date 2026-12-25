#include "ShaderCompile.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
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
bool stuck = false;
std::uint64_t clockNow = 0;
std::map<std::string, const void*> methods;
Object device{"device", "", {}};
Object unusable{"device", "", {}};
Object* options = nullptr;
std::string lastSource;

Object* Make(const std::string& kind, const std::string& text) {
    return new Object{kind, text, {}};
}

std::vector<std::string> pipelines;
std::map<std::string, std::string> files;
std::vector<std::string> libraries;

std::uintptr_t MakeLibrary(const std::string& text, void** error) {
    const bool fails = text.find("crash") != std::string::npos;
    if (fails && error != nullptr) *error = Make("error", errorText);
    clockNow += 1000000000;
    libraries.push_back(text);
    return fails ? 0 : reinterpret_cast<std::uintptr_t>(Make("library", text));
}

std::uintptr_t Send(void* target, void* selector, std::uintptr_t first, std::uintptr_t second, std::uintptr_t third) {
    auto* const object = static_cast<Object*>(target);
    const std::string name = static_cast<const char*>(selector);
    const auto pointer = [](auto* value) { return reinterpret_cast<std::uintptr_t>(value); };
    if (name == "newLibraryWithSource:options:error:") return MakeLibrary(reinterpret_cast<Object*>(first)->text, reinterpret_cast<void**>(third));
    if (name == "newRenderPipelineStateWithDescriptor:error:") {
        const auto text = reinterpret_cast<Object*>(first)->text;
        pipelines.push_back(text.substr(0, text.find('\n')) + "/" + std::to_string(static_cast<Object*>(reinterpret_cast<Object*>(first))->values["setPixelFormat:"]));
        if (text.find("wide") == std::string::npos) return pointer(Make("state", ""));
        *reinterpret_cast<void**>(second) = Make("error", "too wide");
        return 0;
    }
    if (name == "stringWithUTF8String:") return pointer(Make("text", reinterpret_cast<const char*>(first)));
    if (name == "dataWithBytes:length:") return pointer(Make("data", std::string(reinterpret_cast<const char*>(first), second)));
    if (name == "decompressedDataUsingAlgorithm:error:") return first == 3 && object->text[0] == 'z' ? pointer(Make("data", object->text.substr(1))) : 0;
    if (name == "initWithData:encoding:") return pointer(Make("text", reinterpret_cast<Object*>(first)->text));
    if (name == "stringWithContentsOfFile:encoding:error:") {
        const auto file = files.find(reinterpret_cast<Object*>(first)->text);
        return file != files.end() ? pointer(Make("text", file->second)) : 0;
    }
    if (name == "writeToFile:atomically:encoding:error:") return files[reinterpret_cast<Object*>(first)->text] = object->text, second == 1 && third == 4;
    if (name == "containsString:") return object->text.find(reinterpret_cast<Object*>(first)->text) != std::string::npos;
    if (name == "stringByReplacingOccurrencesOfString:withString:") {
        std::string text = object->text;
        const std::string from = reinterpret_cast<Object*>(first)->text;
        const std::string to = reinterpret_cast<Object*>(second)->text;
        for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
        return pointer(Make("text", text));
    }
    if (name == "alloc" || name == "new") return pointer(Make(object->kind, ""));
    if (name == "autorelease" || name == "colorAttachments" || name == "objectAtIndexedSubscript:") return pointer(object);
    if (name == "stringByAppendingString:") return pointer(Make("text", object->text + reinterpret_cast<Object*>(first)->text));
    if (name == "pixelFormat" || name == "depthAttachmentPixelFormat" || name == "rasterSampleCount") return 7;
    if (name == "retain") return ++object->references, pointer(object);
    if (name == "isEqualToString:") return object->text == reinterpret_cast<Object*>(first)->text;
    if (name == "newFunctionWithName:") return pointer(Make("function", object->text + "/" + reinterpret_cast<Object*>(first)->text));
    if (name == "setFragmentFunction:") return object->text = reinterpret_cast<Object*>(first)->text, 0;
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
void* FindClass(const char* name) { return Make(name, ""); }

void Compile(void*, void*, void* source, void* given, void* handler) {
    options = static_cast<Object*>(given);
    lastSource = static_cast<Object*>(source)->text;
    const auto* const block = static_cast<const Block*>(handler);
    if ((block->flags >> 28 & 1) == 0 || block->type != &blocks) std::exit(1);
    const bool fails = crashes > 0 || !lastWayWorks;
    if (crashes > 0) --crashes;
    clockNow += 1500000000;
    Object* const error = fails ? Make("error", errorText) : nullptr;
    reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, fails ? nullptr : source, error);
}

int renderCrashes = 0;

void Render(void*, void*, void* descriptor, void* handler) {
    const auto* const block = static_cast<const Block*>(handler);
    if (renderCrashes > 0) {
        --renderCrashes;
        reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, nullptr, Make("error", "XPC_ERROR"));
        return;
    }
    reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<std::uintptr_t>(block->invoke))(block, descriptor != &unusable ? descriptor : nullptr, descriptor != &unusable ? nullptr : Make("error", "no state"));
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
            {"method_setImplementation", reinterpret_cast<void*>(Replace)}, {"MTLCreateSystemDefaultDevice", reinterpret_cast<void*>(CreateDevice)}, {"objc_getClass", reinterpret_cast<void*>(FindClass)}};
        const auto at = found.find(name);
        return at == found.end() ? nullptr : at->second;
    }
    static void* Allocate(std::size_t size) { return std::malloc(size); }
    static std::uint64_t Now() { return clockNow; }
    static void WriteMemory(Line& line) { line.text += " memory"; }
    static void* Thread() {
        static thread_local int mark = 0;
        return &mark;
    }
    static bool Run(void* (*entry)(void*), void* argument) {
        if (stuck) return true;
        std::thread(entry, argument).join();
        return true;
    }
    static void Sleep(unsigned int) { ++sleeps; }
    static const char* Home() { return "/home"; }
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

std::string Trials(const std::vector<std::pair<std::string, unsigned int>>& sources) {
    std::string bytes;
    const auto word = [&](std::size_t value) {
        for (int shift = 0; shift < 32; shift += 8) bytes += static_cast<char>(value >> shift & 255);
    };
    word(0x32585253);
    word(sources.size());
    for (const auto& [text, flags] : sources) {
        word(text.size() + 1);
        word(text.size() + 1);
        word(flags);
        bytes += text + '\0' + "z" + text;
    }
    return bytes;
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
    crashes = 1;
    const std::string text(2000, 'm');
    passed = Expect("retried for size", CompileOnce(text) == "made;" && sleeps == 1 && options->values["setOptimizationLevel:"] == 1 && !options->values.contains("setMathMode:") && blocks == 0 &&
        Has(" shader 2 failed, way first, ms 1500 source bytes 2000 math 0 language 0x40000 others underway 0 compiled before 1 memory\n") && Has(" shader error Compilation failed due to") &&
        Has(" shader source 2 deflate\n shader part 2 bzmmm") && Has(" shader source end 2\n") && Has(" shader 2 compiled after all, way for size,")) && passed;
    crashes = 1;
    passed = Expect("useful way first", CompileOnce("next") == "made;" && sleeps == 1 && options->values["setOptimizationLevel:"] == 1 && !Has("way again")) && passed;
    lastWayWorks = false;
    passed = Expect("gives up with the error", CompileOnce("never") == "error " + errorText + ";" && sleeps == 4 && Has(" with fast math, ms") && Has(" way again, ms") && blocks == 0) && passed;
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
    render(&device, nullptr, &unusable, &two);
    passed = Expect("failed pipeline", results.back() == "error no state" && Has(" render pipeline failed, ms 0 color formats") && Has(" shader error no state\n") && Has(" deflate\n") && blocks == 0) && passed;
    renderCrashes = 1;
    output.clear();
    sleeps = 0;
    render(&device, nullptr, &device, &two);
    passed = Expect("a lost compiler is left to the player", results.back() == "error XPC_ERROR" && sleeps == 0 && Has(" render pipeline failed, ms 0 color formats") && blocks == 0) && passed;
    const auto trials = Trials({{"crash", 3}, {"wide", 3}, {"part", 2}, {"small", 3}, {"smaller", 11}, {"later", 12}});
    output.clear();
    sleeps = 0;
    stuck = true;
    stop_report::ShaderCompile<Host>::Try(reinterpret_cast<const std::uint8_t*>(trials.data()), trials.size());
    stuck = false;
    passed = Expect("a trial that hangs", sleeps == 360 && Has(" shader trials take too long, the game starts without the rest\n")) && passed;
    output.clear();
    pipelines.clear();
    stop_report::ShaderCompile<Host>::Try(reinterpret_cast<const std::uint8_t*>(trials.data()), trials.size());
    passed = Expect("trials", pipelines == std::vector<std::string>{"wide/main0/115", "part/main0/115", "small/main0/115", "small/main0/92", "small/main0/90", "small/main0/70", "small/main0/80", "smaller/115"} &&
        Has(" shader trial 0 crash, library failed, ms 1000 memory\n") && Has(" shader trial 1 wide, library made, ms 1000 memory\n shader trial 1 wide, pipeline failed, ms 0 memory\n shader error too wide\n") &&
        Has(" shader trial 3 small, pipeline made, ms 0 memory\n") && Has(" with a version that works\n") && !Has("trials take too long")) && passed;
    crashes = 1;
    lastWayWorks = true;
    errorText = "XPC_ERROR";
    pipelines.clear();
    passed = Expect("replaced", CompileOnce("crash") == "made;" && Has(" shader trial 5 later, pipeline made,") && Has(" the shader is replaced by its first working version\n") && !Has("shader source") && sleeps == 1 &&
        pipelines == std::vector<std::string>{"later/115"} && blocks == 0) && passed;
    output.clear();
    render(&device, nullptr, &device, &two);
    passed = Expect("next pipeline reported", Has(" render pipeline made, ms 0 color formats 7 7 7 7 depth format 7 samples 7 libraries compiled") && blocks == 0) && passed;
    crashes = 1;
    passed = Expect("others still retried", CompileOnce("other") == "made;" && Has("compiled after all") && Has("shader error XPC_ERROR")) && passed;
    files.clear();
    output.clear();
    stop_report::ShaderCompile<Host>::MakeKept();
    passed = Expect("nothing kept", output.empty()) && passed;
    crashes = 1;
    passed = Expect("failed shader kept", CompileOnce("large") == "made;" && files == std::map<std::string, std::string>{{"/home/Documents/rx-shader-1.metal", "large"}} && Has(" shader kept for the next start 1\n")) && passed;
    crashes = 1;
    passed = Expect("kept once", CompileOnce("large") == "made;" && files.size() == 1 && !Has("kept")) && passed;
    crashes = 1;
    passed = Expect("second shader kept", CompileOnce("larger") == "made;" && files["/home/Documents/rx-shader-2.metal"] == "larger") && passed;
    output.clear();
    libraries.clear();
    stop_report::ShaderCompile<Host>::MakeKept();
    passed = Expect("kept shaders made", libraries == std::vector<std::string>{"large", "larger"} && Has(" shader trial 1 kept, library made, ms 1000 memory\n shader trial 2 kept, library made, ms 1000 memory\n")) && passed;
    for (int index = 1; index <= 8; ++index) files["/home/Documents/rx-shader-" + std::to_string(index) + ".metal"] = std::to_string(index);
    crashes = 1;
    passed = Expect("no room to keep", CompileOnce("largest") == "made;" && files.size() == 8 && Has(" no room to keep the shader\n")) && passed;
    const std::string slow = "[[clang::optnone]] T spvFMul(T l, T r)\n{\n    return fma(l, r, T(0));\n}\n[[clang::optnone]] T spvFAdd(T l, T r)\n";
    passed = Expect("half functions inline", CompileOnce(slow + "half2 a;") == "made;" && lastSource == "inline T spvFMul(T l, T r)\n{\n    return fma(l, r, T(-0.0));\n}\ninline T spvFAdd(T l, T r)\nhalf2 a;" && blocks == 0) && passed;
    passed = Expect("others unchanged", CompileOnce(slow + "float2 a;") == "made;" && lastSource == slow + "float2 a;") && passed;
    std::puts(passed ? "ok shader compile" : "failed shader compile");
    return passed ? 0 : 1;
}
