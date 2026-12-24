#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class ShaderCompile {
public:
    static bool Install() {
        runtime.send = Host::Find("objc_msgSend");
        runtime.selector = reinterpret_cast<void* (*)(const char*)>(Host::Find("sel_registerName"));
        runtime.pushPool = reinterpret_cast<void* (*)()>(Host::Find("objc_autoreleasePoolPush"));
        runtime.popPool = reinterpret_cast<void (*)(void*)>(Host::Find("objc_autoreleasePoolPop"));
        runtime.copyBlock = reinterpret_cast<void* (*)(const void*)>(Host::Find("_Block_copy"));
        runtime.releaseBlock = reinterpret_cast<void (*)(const void*)>(Host::Find("_Block_release"));
        runtime.blockClass = Host::Find("_NSConcreteGlobalBlock");
        const auto classOf = reinterpret_cast<void* (*)(void*)>(Host::Find("object_getClass"));
        const auto method = reinterpret_cast<void* (*)(void*, void*)>(Host::Find("class_getInstanceMethod"));
        const auto replace = reinterpret_cast<void* (*)(void*, const void*)>(Host::Find("method_setImplementation"));
        const auto createDevice = reinterpret_cast<void* (*)()>(Host::Find("MTLCreateSystemDefaultDevice"));
        if (runtime.send == nullptr || runtime.selector == nullptr || runtime.pushPool == nullptr || runtime.popPool == nullptr || runtime.copyBlock == nullptr ||
            runtime.releaseBlock == nullptr || runtime.blockClass == nullptr || classOf == nullptr || method == nullptr || replace == nullptr || createDevice == nullptr) return false;
        device = createDevice();
        if (device == nullptr) return false;
        void* const type = classOf(device);
        void* const library = method(type, runtime.selector("newLibraryWithSource:options:completionHandler:"));
        void* const render = method(type, runtime.selector("newRenderPipelineStateWithDescriptor:completionHandler:"));
        void* const compute = method(type, runtime.selector("newComputePipelineStateWithDescriptor:options:completionHandler:"));
        if (library == nullptr || render == nullptr || compute == nullptr) return false;
        const auto original = reinterpret_cast<void* (*)(void*)>(Host::Find("method_getImplementation"));
        if (original == nullptr) return false;
        compileLibrary = reinterpret_cast<Compile>(original(library));
        createRender = reinterpret_cast<CreateRender>(original(render));
        createCompute = reinterpret_cast<CreateCompute>(original(compute));
        replace(library, reinterpret_cast<const void*>(CompileLibrary));
        replace(render, reinterpret_cast<const void*>(CreateRenderState));
        replace(compute, reinterpret_cast<const void*>(CreateComputeState));
        return true;
    }

    static void Try(const uint8_t* trials, uint64_t bytes) {
        constexpr uint32_t Magic = 0x54585253;
        constexpr uint64_t LongestNanoseconds = 480000000000;
        if (compileLibrary == nullptr || bytes < 8 || Word(trials) != Magic) return;
        const auto type = reinterpret_cast<void* (*)(const char*)>(Host::Find("objc_getClass"));
        if (type == nullptr) return;
        findClass = type;
        const uint64_t began = Host::Now();
        const uint32_t count = Word(trials + 4);
        const uint8_t* at = trials + 8;
        const uint8_t* const end = trials + bytes;
        __atomic_store_n(&trying, true, __ATOMIC_RELEASE);
        void* const pool = runtime.pushPool();
        void* const vertex = CompileText(MakeText("#include <metal_stdlib>\nusing namespace metal;\nvertex float4 rx_vertex(uint index [[vertex_id]]) { return float4(float(index & 1u), float(index >> 1u), 0.0, 1.0); }\n"), nullptr);
        for (uint32_t index = 0; index < count && end - at >= 12; ++index) {
            const uint32_t nameBytes = Word(at);
            const uint32_t sourceBytes = Word(at + 4);
            const bool complete = Word(at + 8) != 0;
            const char* const name = reinterpret_cast<const char*>(at + 12);
            const uint8_t* const packed = at + 12 + nameBytes;
            if (static_cast<uint64_t>(end - at) < uint64_t{12} + nameBytes + sourceBytes) break;
            at = packed + sourceBytes;
            void* const inner = runtime.pushPool();
            if (void* const source = Unpack(packed, sourceBytes); source != nullptr) {
                if (index == 0) original = Send<void*>(source, "retain");
                if (Host::Now() - began < LongestNanoseconds) TryOne(index, name, source, vertex, complete);
            }
            runtime.popPool(inner);
        }
        runtime.popPool(pool);
        __atomic_store_n(&trying, false, __ATOMIC_RELEASE);
        Line line;
        line.Text(" shader trials end, ms");
        line.Decimal((Host::Now() - began) / 1000000);
        line.Text(substitute != nullptr ? " with a version that works" : " without a version that works");
        line.Write();
    }

private:
    using Line = typename Host::Line;
    using Compile = void (*)(void*, void*, void*, void*, void*);
    using CreateRender = void (*)(void*, void*, void*, void*);
    using CreateCompute = void (*)(void*, void*, void*, uint64_t, void*);

    struct Runtime {
        void* send = nullptr;
        void* (*selector)(const char*) = nullptr;
        void* (*pushPool)() = nullptr;
        void (*popPool)(void*) = nullptr;
        void* (*copyBlock)(const void*) = nullptr;
        void (*releaseBlock)(const void*) = nullptr;
        void* blockClass = nullptr;
    };
    struct BlockSize {
        unsigned long reserved;
        unsigned long size;
    };
    struct Block {
        void* type;
        int flags;
        int reserved;
        const void* invoke;
        const BlockSize* size;
    };
    struct LibraryRequest {
        Block block;
        void* target;
        void* selector;
        void* source;
        void* options;
        void* handler;
        uint64_t started;
        uint64_t bytes;
        uint64_t number;
        unsigned int tried;
        unsigned int way;
    };
    struct StateRequest {
        Block block;
        void* handler;
        uint64_t started;
        const char* kind;
    };
    struct Way {
        const char* name;
        bool small;
        bool olderLanguage;
        bool fastMath;
    };

    static constexpr Way Ways[] = {{"first", false, false, false}, {"again", false, false, false}, {"for size", true, false, false},
        {"for size in language 3.2", true, true, false}, {"for size in language 3.2 with fast math", true, true, true}};
    static constexpr unsigned int WayCount = sizeof(Ways) / sizeof(Ways[0]);
    static constexpr uint64_t SlowNanoseconds = 3000000000;
    static constexpr uint64_t LargeSource = 200000;
    static constexpr unsigned int MostWritten = 8;
    static constexpr unsigned int RecentSources = 4;

    static inline Runtime runtime;
    static inline void* device = nullptr;
    static inline Compile compileLibrary = nullptr;
    static inline CreateRender createRender = nullptr;
    static inline CreateCompute createCompute = nullptr;
    static inline uint64_t compiled = 0;
    static inline uint64_t underway = 0;
    static inline uint64_t requests = 0;
    static inline unsigned int written = 0;
    static inline unsigned int usefulWay = 0;
    static inline void* recent[RecentSources] = {};
    static inline void* (*findClass)(const char*) = nullptr;
    static inline void* original = nullptr;
    static inline void* substitute = nullptr;
    static inline bool trying = false;

    template <typename Result, typename... Arguments>
    static Result Send(void* object, const char* selector, Arguments... arguments) {
        return reinterpret_cast<Result (*)(void*, void*, Arguments...)>(runtime.send)(object, runtime.selector(selector), arguments...);
    }

    static Block MakeBlock(const void* invoke, const BlockSize& size) {
        constexpr int Global = 1 << 28;
        return {runtime.blockClass, Global, 0, invoke, &size};
    }

    static const char* ErrorText(void* error) {
        void* const text = error != nullptr ? Send<void*>(error, "localizedDescription") : nullptr;
        const char* const value = text != nullptr ? Send<const char*>(text, "UTF8String") : nullptr;
        return value != nullptr ? value : "no error text";
    }

    static bool Contains(const char* text, const char* part) {
        for (; *text != 0; ++text) {
            size_t index = 0;
            while (part[index] != 0 && text[index] == part[index]) ++index;
            if (part[index] == 0) return true;
        }
        return false;
    }

    static uint32_t Word(const uint8_t* bytes) {
        return static_cast<uint32_t>(bytes[0]) | static_cast<uint32_t>(bytes[1]) << 8 | static_cast<uint32_t>(bytes[2]) << 16 | static_cast<uint32_t>(bytes[3]) << 24;
    }

    static void* MakeText(const char* text) {
        return Send<void*>(findClass("NSString"), "stringWithUTF8String:", text);
    }

    static void* Unpack(const uint8_t* packed, uint64_t bytes) {
        constexpr int64_t Zlib = 3;
        constexpr uint64_t Utf8 = 4;
        void* const data = Send<void*>(findClass("NSData"), "dataWithBytes:length:", static_cast<const void*>(packed), bytes);
        void* const text = Send<void*>(data, "decompressedDataUsingAlgorithm:error:", Zlib, static_cast<void*>(nullptr));
        return text != nullptr ? Send<void*>(Send<void*>(Send<void*>(findClass("NSString"), "alloc"), "initWithData:encoding:", text, Utf8), "autorelease") : nullptr;
    }

    static void* CompileText(void* source, void** error) {
        void* const options = Send<void*>(Send<void*>(findClass("MTLCompileOptions"), "new"), "autorelease");
        Send<void>(options, "setLanguageVersion:", uint64_t{0x40000});
        Send<void>(options, "setMathMode:", int64_t{0});
        Send<void>(options, "setMathFloatingPointFunctions:", int64_t{1});
        return Send<void*>(device, "newLibraryWithSource:options:error:", source, options, error);
    }

    static void WaitForCompiler() {
        const bool before = __atomic_exchange_n(&trying, true, __ATOMIC_ACQ_REL);
        for (char letter = 'a'; letter <= 'z'; ++letter) {
            char text[] = "kernel void rx_check_a() {}";
            text[21] = letter;
            Host::Sleep(1000000);
            if (void* const library = CompileText(MakeText(text), nullptr); library != nullptr) {
                Send<void>(library, "release");
                break;
            }
        }
        __atomic_store_n(&trying, before, __ATOMIC_RELEASE);
    }

    static void WriteTrial(uint32_t index, const char* name, const char* step, bool made, uint64_t nanoseconds, void* error) {
        Line line;
        line.Text(" shader trial");
        line.Decimal(index);
        line.Text(" ");
        line.Text(name);
        line.Text(step);
        line.Text(made ? " made, ms" : " failed, ms");
        line.Decimal(nanoseconds / 1000000);
        line.Write();
        if (!made) WriteError(ErrorText(error));
    }

    static void TryOne(uint32_t index, const char* name, void* source, void* vertex, bool complete) {
        constexpr uint64_t HalfFloats = 115;
        void* error = nullptr;
        uint64_t started = Host::Now();
        void* const library = CompileText(source, &error);
        WriteTrial(index, name, ", library", library != nullptr, Host::Now() - started, error);
        if (library == nullptr) {
            WaitForCompiler();
            return;
        }
        void* const descriptor = Send<void*>(Send<void*>(findClass("MTLRenderPipelineDescriptor"), "new"), "autorelease");
        Send<void>(descriptor, "setVertexFunction:", Send<void*>(Send<void*>(vertex, "newFunctionWithName:", MakeText("rx_vertex")), "autorelease"));
        Send<void>(descriptor, "setFragmentFunction:", Send<void*>(Send<void*>(library, "newFunctionWithName:", MakeText("main0")), "autorelease"));
        Send<void>(Send<void*>(Send<void*>(descriptor, "colorAttachments"), "objectAtIndexedSubscript:", uint64_t{0}), "setPixelFormat:", HalfFloats);
        error = nullptr;
        started = Host::Now();
        void* const state = Send<void*>(device, "newRenderPipelineStateWithDescriptor:error:", descriptor, &error);
        WriteTrial(index, name, ", pipeline", state != nullptr, Host::Now() - started, error);
        if (state == nullptr) WaitForCompiler();
        else Send<void>(state, "release");
        if (state != nullptr && complete && substitute == nullptr) substitute = library;
        else Send<void>(library, "release");
    }

    static void WriteError(const char* text) {
        Line line;
        line.Text(" shader error ");
        char letter[2] = {};
        for (int index = 0; index < 600 && text[index] != 0; ++index) {
            letter[0] = text[index] == '\n' ? ' ' : text[index];
            line.Text(letter);
        }
        line.Write();
    }

    static void WriteSource(uint64_t number, void* source) {
        constexpr uint64_t Utf8 = 4;
        constexpr int64_t Zlib = 3;
        constexpr int PartBytes = 760;
        if (__atomic_fetch_add(&written, 1, __ATOMIC_RELAXED) >= MostWritten) return;
        void* data = Send<void*>(source, "dataUsingEncoding:", Utf8);
        void* const small = data != nullptr ? Send<void*>(data, "compressedDataUsingAlgorithm:error:", Zlib, static_cast<void*>(nullptr)) : nullptr;
        if (small != nullptr) data = small;
        void* const text = data != nullptr ? Send<void*>(data, "base64EncodedStringWithOptions:", uint64_t{0}) : nullptr;
        const char* letters = text != nullptr ? Send<const char*>(text, "UTF8String") : nullptr;
        Line line;
        line.Text(" shader source");
        line.Decimal(number);
        line.Text(letters == nullptr ? " unavailable" : small != nullptr ? " deflate" : " plain");
        line.Write();
        while (letters != nullptr && *letters != 0) {
            char part[PartBytes + 1];
            int size = 0;
            while (size < PartBytes && *letters != 0) part[size++] = *letters++;
            part[size] = 0;
            line.Text(" shader part");
            line.Decimal(number);
            line.Text(" ");
            line.Text(part);
            line.Write();
        }
        line.Text(" shader source end");
        line.Decimal(number);
        line.Write();
    }

    static void WriteRequest(const LibraryRequest& request, const char* result, uint64_t nanoseconds) {
        Line line;
        line.Text(" shader");
        line.Decimal(request.number);
        line.Text(" ");
        line.Text(result);
        line.Text(", way ");
        line.Text(Ways[request.way].name);
        line.Text(", ms");
        line.Decimal(nanoseconds / 1000000);
        line.Text(" source bytes");
        line.Decimal(request.bytes);
        line.Text(" math");
        line.Decimal(static_cast<uint64_t>(Send<int64_t>(request.options, "mathMode")));
        line.Text(" language");
        line.Hex(Send<uint64_t>(request.options, "languageVersion"));
        line.Text(" others underway");
        line.Decimal(__atomic_load_n(&underway, __ATOMIC_RELAXED));
        line.Text(" compiled before");
        line.Decimal(__atomic_load_n(&compiled, __ATOMIC_RELAXED));
        line.Text(" available MB");
        line.Decimal(Host::AvailableMegabytes());
        line.Write();
    }

    static void Start(LibraryRequest* request) {
        __atomic_fetch_add(&underway, 1, __ATOMIC_RELAXED);
        request->started = Host::Now();
        compileLibrary(request->target, request->selector, request->source, request->options, request);
    }

    static bool Retry(const LibraryRequest& failed) {
        unsigned int way = __atomic_load_n(&usefulWay, __ATOMIC_RELAXED);
        if ((failed.tried >> way & 1) != 0)
            for (way = 0; way < WayCount && (failed.tried >> way & 1) != 0;) ++way;
        if (way == WayCount) return false;
        auto* const request = static_cast<LibraryRequest*>(Host::Allocate(sizeof(LibraryRequest)));
        if (request == nullptr) return false;
        *request = failed;
        request->way = way;
        request->tried |= 1u << way;
        request->options = Send<void*>(failed.options, "copy");
        if (Ways[way].small) Send<void>(request->options, "setOptimizationLevel:", int64_t{1});
        if (Ways[way].olderLanguage) Send<void>(request->options, "setLanguageVersion:", uint64_t{0x30002});
        if (Ways[way].fastMath) {
            Send<void>(request->options, "setMathMode:", int64_t{2});
            Send<void>(request->options, "setMathFloatingPointFunctions:", int64_t{0});
        }
        Host::Sleep(1000000);
        Start(request);
        return true;
    }

    static void LibraryDone(LibraryRequest* request, void* library, void* error) {
        void* const pool = runtime.pushPool();
        const uint64_t elapsed = Host::Now() - request->started;
        __atomic_fetch_sub(&underway, 1, __ATOMIC_RELAXED);
        bool again = false;
        if (library != nullptr) {
            __atomic_fetch_add(&compiled, 1, __ATOMIC_RELAXED);
            if (request->way != 0) __atomic_store_n(&usefulWay, request->way, __ATOMIC_RELAXED);
            if (request->way != 0 || elapsed >= SlowNanoseconds || request->bytes >= LargeSource) WriteRequest(*request, request->way != 0 ? "compiled after all" : "compiled", elapsed);
        } else {
            const char* const text = ErrorText(error);
            WriteRequest(*request, "failed", elapsed);
            WriteError(text);
            if (original != nullptr && Send<bool>(request->source, "isEqualToString:", original)) {
                library = substitute;
                if (library != nullptr) {
                    Send<void*>(library, "retain");
                    WaitForCompiler();
                }
                Line line;
                line.Text(library != nullptr ? " the shader is replaced by its first working version" : " no version of the shader works");
                line.Write();
            } else {
                if (request->way == 0) WriteSource(request->number, request->source);
                again = Contains(text, "XPC_ERROR") && Retry(*request);
            }
        }
        if (!again) {
            const auto* const handler = static_cast<const Block*>(request->handler);
            reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, library, error);
            runtime.releaseBlock(handler);
            Send<void>(request->source, "release");
            Send<void>(request->options, "release");
        }
        runtime.popPool(pool);
    }

    static void CompileLibrary(void* target, void* selector, void* source, void* options, void* handler) {
        static constexpr BlockSize Size{0, sizeof(LibraryRequest)};
        auto* const request = !__atomic_load_n(&trying, __ATOMIC_ACQUIRE) && source != nullptr && options != nullptr && handler != nullptr ? static_cast<LibraryRequest*>(Host::Allocate(sizeof(LibraryRequest))) : nullptr;
        if (request == nullptr) {
            compileLibrary(target, selector, source, options, handler);
            return;
        }
        constexpr uint64_t Utf8 = 4;
        const uint64_t number = __atomic_add_fetch(&requests, 1, __ATOMIC_RELAXED);
        *request = {MakeBlock(reinterpret_cast<const void*>(LibraryDone), Size), target, selector, Send<void*>(source, "copy"), Send<void*>(options, "copy"),
            runtime.copyBlock(handler), 0, Send<uint64_t>(source, "lengthOfBytesUsingEncoding:", Utf8), number, 1, 0};
        void* const old = __atomic_exchange_n(&recent[number % RecentSources], Send<void*>(source, "copy"), __ATOMIC_ACQ_REL);
        if (old != nullptr) Send<void>(old, "release");
        Start(request);
    }

    static void StateDone(const StateRequest& request, void* state, void* error) {
        const uint64_t elapsed = Host::Now() - request.started;
        if (state != nullptr && elapsed < SlowNanoseconds) return;
        void* const pool = runtime.pushPool();
        Line line;
        line.Text(" ");
        line.Text(request.kind);
        line.Text(state != nullptr ? " pipeline was slow, ms" : " pipeline failed, ms");
        line.Decimal(elapsed / 1000000);
        line.Text(" libraries compiled");
        line.Decimal(__atomic_load_n(&compiled, __ATOMIC_RELAXED));
        line.Text(" available MB");
        line.Decimal(Host::AvailableMegabytes());
        line.Write();
        if (state == nullptr) {
            WriteError(ErrorText(error));
            for (unsigned int index = 0; index < RecentSources; ++index)
                if (void* const source = __atomic_exchange_n(&recent[index], nullptr, __ATOMIC_ACQ_REL); source != nullptr) WriteSource(1000000 + index, source);
        }
        runtime.popPool(pool);
    }

    static void RenderDone(StateRequest* request, void* state, void* error) {
        StateDone(*request, state, error);
        const auto* const handler = static_cast<const Block*>(request->handler);
        reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, state, error);
        runtime.releaseBlock(handler);
    }

    static void ComputeDone(StateRequest* request, void* state, void* reflection, void* error) {
        StateDone(*request, state, error);
        const auto* const handler = static_cast<const Block*>(request->handler);
        reinterpret_cast<void (*)(const void*, void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, state, reflection, error);
        runtime.releaseBlock(handler);
    }

    static StateRequest* MakeState(void* handler, const void* invoke, const char* kind) {
        static constexpr BlockSize Size{0, sizeof(StateRequest)};
        auto* const request = handler != nullptr ? static_cast<StateRequest*>(Host::Allocate(sizeof(StateRequest))) : nullptr;
        if (request != nullptr) *request = {MakeBlock(invoke, Size), runtime.copyBlock(handler), Host::Now(), kind};
        return request;
    }

    static void CreateRenderState(void* target, void* selector, void* descriptor, void* handler) {
        StateRequest* const request = MakeState(handler, reinterpret_cast<const void*>(RenderDone), "render");
        createRender(target, selector, descriptor, request != nullptr ? request : handler);
    }

    static void CreateComputeState(void* target, void* selector, void* descriptor, uint64_t options, void* handler) {
        StateRequest* const request = MakeState(handler, reinterpret_cast<const void*>(ComputeDone), "compute");
        createCompute(target, selector, descriptor, options, request != nullptr ? request : handler);
    }
};

}
