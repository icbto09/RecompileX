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

    static void Try(const uint8_t* source, uint64_t bytes) {
        constexpr uint32_t Magic = 0x32585253;
        if (compileLibrary == nullptr || bytes < 8 || Word(source) != Magic) return;
        findClass = reinterpret_cast<void* (*)(const char*)>(Host::Find("objc_getClass"));
        if (findClass == nullptr) return;
        trials = source;
        trialBytes = bytes;
        if (!Wait(TryBefore, beforeDone, 180)) {
            Line line;
            line.Text(" shader trials take too long, the game starts without the rest");
            line.Write();
        }
    }

    static void MakeKept() {
        findClass = reinterpret_cast<void* (*)(const char*)>(Host::Find("objc_getClass"));
        if (compileLibrary == nullptr || findClass == nullptr) return;
        __atomic_store_n(&keptDone, 0, __ATOMIC_RELEASE);
        if (!Wait(MakeKeptOnes, keptDone, 120)) {
            Line line;
            line.Text(" kept shaders take too long, the game starts without the rest");
            line.Write();
        }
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
        void* target;
        void* selector;
        void* descriptor;
        int tries;
    };
    struct Replacement {
        LibraryRequest* request;
        void* error;
    };
    struct Way {
        const char* name;
        bool small;
        bool olderLanguage;
        bool fastMath;
    };

    static constexpr Way Ways[] = {{"first", false, false, false}, {"for size", true, false, false}, {"for size in language 3.2", true, true, false},
        {"for size in language 3.2 with fast math", true, true, true}, {"again", false, false, false}};
    static constexpr unsigned int WayCount = sizeof(Ways) / sizeof(Ways[0]);
    static constexpr uint64_t SlowNanoseconds = 3000000000;
    static constexpr uint32_t Usable = 1;
    static constexpr uint32_t Before = 2;
    static constexpr uint32_t During = 4;
    static constexpr uint32_t Fresh = 8;
    static constexpr uint64_t HalfFloats = 115;
    static constexpr uint64_t LargeSource = 200000;
    static constexpr unsigned int MostWritten = 8;
    static constexpr int MostKept = 8;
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
    static inline void* tryingThread = nullptr;
    static inline const uint8_t* trials = nullptr;
    static inline uint64_t trialBytes = 0;
    static inline int beforeDone = 0;
    static inline int duringDone = 0;
    static inline int nextPipelines = 0;
    static inline int keptDone = 0;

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
        void* const before = __atomic_exchange_n(&tryingThread, Host::Thread(), __ATOMIC_ACQ_REL);
        for (char letter = 'a'; letter <= 'z'; ++letter) {
            char text[] = "kernel void rx_check_a() {}";
            text[21] = letter;
            Host::Sleep(1000000);
            if (void* const library = CompileText(MakeText(text), nullptr); library != nullptr) {
                Send<void>(library, "release");
                break;
            }
        }
        __atomic_store_n(&tryingThread, before, __ATOMIC_RELEASE);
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
        Host::WriteMemory(line);
        line.Write();
        if (!made) WriteError(ErrorText(error));
    }

    static void* MakeState(void* library, void* vertex, uint64_t format, void** error) {
        void* const descriptor = Send<void*>(Send<void*>(findClass("MTLRenderPipelineDescriptor"), "new"), "autorelease");
        Send<void>(descriptor, "setVertexFunction:", Send<void*>(Send<void*>(vertex, "newFunctionWithName:", MakeText("rx_vertex")), "autorelease"));
        Send<void>(descriptor, "setFragmentFunction:", Send<void*>(Send<void*>(library, "newFunctionWithName:", MakeText("main0")), "autorelease"));
        Send<void>(Send<void*>(Send<void*>(descriptor, "colorAttachments"), "objectAtIndexedSubscript:", uint64_t{0}), "setPixelFormat:", format);
        return Send<void*>(device, "newRenderPipelineStateWithDescriptor:error:", descriptor, error);
    }

    static void TryOne(uint32_t index, const char* name, void* source, void* vertex, bool usable) {
        constexpr uint64_t OtherFormats[] = {92, 90, 70, 80};
        void* error = nullptr;
        uint64_t started = Host::Now();
        void* const library = CompileText(source, &error);
        WriteTrial(index, name, ", library", library != nullptr, Host::Now() - started, error);
        if (library == nullptr) {
            WaitForCompiler();
            return;
        }
        error = nullptr;
        started = Host::Now();
        void* const state = MakeState(library, vertex, HalfFloats, &error);
        WriteTrial(index, name, ", pipeline", state != nullptr, Host::Now() - started, error);
        if (state == nullptr) {
            WaitForCompiler();
            Send<void>(library, "release");
            return;
        }
        Send<void>(state, "release");
        if (!usable || __atomic_load_n(&substitute, __ATOMIC_ACQUIRE) != nullptr) {
            Send<void>(library, "release");
            return;
        }
        for (const uint64_t format : OtherFormats) {
            error = nullptr;
            started = Host::Now();
            void* const other = MakeState(library, vertex, format, &error);
            WriteTrial(index, name, ", other color format", other != nullptr, Host::Now() - started, error);
            if (other != nullptr) Send<void>(other, "release");
        }
        __atomic_store_n(&substitute, library, __ATOMIC_RELEASE);
    }

    static void TryAll(uint32_t when) {
        constexpr uint64_t LongestNanoseconds = 120000000000;
        const uint64_t began = Host::Now();
        const uint32_t count = Word(trials + 4);
        const uint8_t* at = trials + 8;
        const uint8_t* const end = trials + trialBytes;
        void* const pool = runtime.pushPool();
        void* const vertex = CompileText(MakeText("#include <metal_stdlib>\nusing namespace metal;\nvertex float4 rx_vertex(uint index [[vertex_id]]) { return float4(float(index & 1u), float(index >> 1u), 0.0, 1.0); }\n"), nullptr);
        for (uint32_t index = 0; vertex != nullptr && index < count && end - at >= 12; ++index) {
            const uint32_t nameBytes = Word(at);
            const uint32_t sourceBytes = Word(at + 4);
            const uint32_t flags = Word(at + 8);
            const char* const name = reinterpret_cast<const char*>(at + 12);
            const uint8_t* const packed = at + 12 + nameBytes;
            if (static_cast<uint64_t>(end - at) < uint64_t{12} + nameBytes + sourceBytes) break;
            at = packed + sourceBytes;
            const bool first = index == 0 && original == nullptr;
            if (!first && ((flags & when) == 0 || Host::Now() - began >= LongestNanoseconds)) continue;
            void* const inner = runtime.pushPool();
            if (void* source = Unpack(packed, sourceBytes); source != nullptr) {
                if (first) __atomic_store_n(&original, Send<void*>(source, "retain"), __ATOMIC_RELEASE);
                if ((flags & Fresh) != 0) {
                    char comment[] = "\n// 0000000000000000";
                    uint64_t value = Host::Now();
                    for (int digit = 19; digit > 3; --digit, value >>= 4) comment[digit] = "0123456789abcdef"[value & 15];
                    source = Send<void*>(source, "stringByAppendingString:", MakeText(comment));
                }
                if ((flags & when) != 0) TryOne(index, name, source, vertex, (flags & Usable) != 0);
            }
            runtime.popPool(inner);
        }
        runtime.popPool(pool);
        Line line;
        line.Text(" shader trials end, ms");
        line.Decimal((Host::Now() - began) / 1000000);
        line.Text(__atomic_load_n(&substitute, __ATOMIC_ACQUIRE) != nullptr ? " with a version that works" : " without a version that works");
        line.Write();
    }

    static bool Wait(void* (*entry)(void*), int& done, int seconds) {
        if (!Host::Run(entry, nullptr)) return true;
        for (int wait = 0; wait < 2 * seconds; ++wait) {
            if (__atomic_load_n(&done, __ATOMIC_ACQUIRE) != 0) return true;
            Host::Sleep(500000);
        }
        __atomic_store_n(&done, 1, __ATOMIC_RELEASE);
        return false;
    }

    static void* TryBefore(void*) {
        __atomic_store_n(&tryingThread, Host::Thread(), __ATOMIC_RELEASE);
        TryAll(Before);
        __atomic_store_n(&tryingThread, nullptr, __ATOMIC_RELEASE);
        __atomic_store_n(&beforeDone, 1, __ATOMIC_RELEASE);
        return nullptr;
    }

    static void* TryDuring(void*) {
        void* const pool = runtime.pushPool();
        WaitForCompiler();
        runtime.popPool(pool);
        __atomic_store_n(&tryingThread, Host::Thread(), __ATOMIC_RELEASE);
        TryAll(During);
        __atomic_store_n(&tryingThread, nullptr, __ATOMIC_RELEASE);
        __atomic_store_n(&duringDone, 1, __ATOMIC_RELEASE);
        return nullptr;
    }

    static void* KeptPath(int index) {
        constexpr size_t Most = 1000;
        const char* const home = Host::Home();
        if (home == nullptr) return nullptr;
        char path[Most + 40];
        size_t size = 0;
        while (size < Most && home[size] != 0) path[size] = home[size], ++size;
        if (home[size] != 0) return nullptr;
        for (const char letter : "/Documents/rx-shader-") if (letter != 0) path[size++] = letter;
        path[size++] = static_cast<char>('0' + index);
        for (const char letter : ".metal") path[size++] = letter;
        return MakeText(path);
    }

    static void* ReadKept(int index) {
        void* const path = KeptPath(index);
        return path != nullptr ? Send<void*>(findClass("NSString"), "stringWithContentsOfFile:encoding:error:", path, uint64_t{4}, static_cast<void*>(nullptr)) : nullptr;
    }

    static void Keep(void* source) {
        Line line;
        for (int index = 1; findClass != nullptr && index <= MostKept; ++index) {
            void* const known = ReadKept(index);
            if (known != nullptr && Send<bool>(known, "isEqualToString:", source)) return;
            if (known != nullptr) continue;
            void* const path = KeptPath(index);
            const bool done = path != nullptr && Send<bool>(source, "writeToFile:atomically:encoding:error:", path, true, uint64_t{4}, static_cast<void*>(nullptr));
            line.Text(done ? " shader kept for the next start" : " shader not kept for the next start");
            line.Decimal(static_cast<uint64_t>(index));
            line.Write();
            return;
        }
        line.Text(" no room to keep the shader");
        line.Write();
    }

    static void* MakeKeptOnes(void*) {
        __atomic_store_n(&tryingThread, Host::Thread(), __ATOMIC_RELEASE);
        for (int index = 1; index <= MostKept && __atomic_load_n(&keptDone, __ATOMIC_ACQUIRE) == 0; ++index) {
            void* const pool = runtime.pushPool();
            if (void* const source = ReadKept(index); source != nullptr) {
                void* error = nullptr;
                const uint64_t started = Host::Now();
                void* const library = CompileText(source, &error);
                WriteTrial(static_cast<uint32_t>(index), "kept", ", library", library != nullptr, Host::Now() - started, error);
                if (library != nullptr) Send<void>(library, "release");
                else WaitForCompiler();
            }
            runtime.popPool(pool);
        }
        __atomic_store_n(&tryingThread, nullptr, __ATOMIC_RELEASE);
        __atomic_store_n(&keptDone, 1, __ATOMIC_RELEASE);
        return nullptr;
    }

    static bool HasText(void* text, const char* part) { return Send<bool>(text, "containsString:", MakeText(part)); }

    static void* WithInlineHalves(void* source) {
        constexpr const char* Slow = "[[clang::optnone]] T spvF";
        if (findClass == nullptr || !HasText(source, Slow) || !HasText(source, "half2")) return source;
        void* const faster = Send<void*>(source, "stringByReplacingOccurrencesOfString:withString:", MakeText(Slow), MakeText("inline T spvF"));
        return Send<void*>(faster, "stringByReplacingOccurrencesOfString:withString:", MakeText("return fma(l, r, T(0));"), MakeText("return fma(l, r, T(-0.0));"));
    }

    static void* Replace(void* argument) {
        auto* const replacement = static_cast<Replacement*>(argument);
        void* const pool = runtime.pushPool();
        if (__atomic_load_n(&duringDone, __ATOMIC_ACQUIRE) == 0 && !Wait(TryDuring, duringDone, 150)) {
            Line line;
            line.Text(" shader trials take too long, the game goes on without the rest");
            line.Write();
        }
        void* const library = __atomic_load_n(&substitute, __ATOMIC_ACQUIRE);
        Line line;
        line.Text(library != nullptr ? " the shader is replaced by its first working version" : " no version of the shader works");
        line.Write();
        if (library != nullptr) Send<void*>(library, "retain");
        __atomic_store_n(&nextPipelines, 4, __ATOMIC_RELEASE);
        Finish(replacement->request, library, replacement->error);
        runtime.popPool(pool);
        return nullptr;
    }

    static void Finish(LibraryRequest* request, void* library, void* error) {
        const auto* const handler = static_cast<const Block*>(request->handler);
        reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, library, error);
        runtime.releaseBlock(handler);
        Send<void>(request->source, "release");
        Send<void>(request->options, "release");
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
        Host::WriteMemory(line);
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
            void* const known = __atomic_load_n(&original, __ATOMIC_ACQUIRE);
            if (known != nullptr && Send<bool>(request->source, "isEqualToString:", known)) {
                auto* const replacement = static_cast<Replacement*>(Host::Allocate(sizeof(Replacement)));
                if (replacement != nullptr) {
                    *replacement = {request, error != nullptr ? Send<void*>(error, "retain") : nullptr};
                    again = Host::Run(Replace, replacement);
                }
            } else {
                if (request->way == 0) WriteSource(request->number, request->source);
                if (request->way == 0 && Contains(text, "XPC_ERROR")) Keep(request->source);
                again = Contains(text, "XPC_ERROR") && Retry(*request);
            }
        }
        if (!again) Finish(request, library, error);
        runtime.popPool(pool);
    }

    static void CompileLibrary(void* target, void* selector, void* source, void* options, void* handler) {
        static constexpr BlockSize Size{0, sizeof(LibraryRequest)};
        auto* const request = __atomic_load_n(&tryingThread, __ATOMIC_ACQUIRE) != Host::Thread() && source != nullptr && options != nullptr && handler != nullptr ? static_cast<LibraryRequest*>(Host::Allocate(sizeof(LibraryRequest))) : nullptr;
        if (request == nullptr) {
            compileLibrary(target, selector, source, options, handler);
            return;
        }
        constexpr uint64_t Utf8 = 4;
        void* const pool = runtime.pushPool();
        source = WithInlineHalves(source);
        const uint64_t number = __atomic_add_fetch(&requests, 1, __ATOMIC_RELAXED);
        *request = {MakeBlock(reinterpret_cast<const void*>(LibraryDone), Size), target, selector, Send<void*>(source, "copy"), Send<void*>(options, "copy"),
            runtime.copyBlock(handler), 0, Send<uint64_t>(source, "lengthOfBytesUsingEncoding:", Utf8), number, 1, 0};
        void* const old = __atomic_exchange_n(&recent[number % RecentSources], Send<void*>(source, "copy"), __ATOMIC_ACQ_REL);
        if (old != nullptr) Send<void>(old, "release");
        runtime.popPool(pool);
        Start(request);
    }

    static void WriteFormats(Line& line, void* descriptor) {
        void* const colors = Send<void*>(descriptor, "colorAttachments");
        line.Text(" color formats");
        for (uint64_t index = 0; index < 4; ++index) line.Decimal(Send<uint64_t>(Send<void*>(colors, "objectAtIndexedSubscript:", index), "pixelFormat"));
        line.Text(" depth format");
        line.Decimal(Send<uint64_t>(descriptor, "depthAttachmentPixelFormat"));
        line.Text(" samples");
        line.Decimal(Send<uint64_t>(descriptor, "rasterSampleCount"));
    }

    static bool StateDone(const StateRequest& request, void* state, void* error) {
        constexpr int MostTries = 3;
        const uint64_t elapsed = Host::Now() - request.started;
        const bool watched = __atomic_load_n(&nextPipelines, __ATOMIC_ACQUIRE) > 0 && __atomic_fetch_sub(&nextPipelines, 1, __ATOMIC_ACQ_REL) > 0;
        if (state != nullptr && elapsed < SlowNanoseconds && !watched) return false;
        void* const pool = runtime.pushPool();
        const char* const text = state == nullptr ? ErrorText(error) : "";
        const bool again = state == nullptr && request.descriptor != nullptr && request.tries < MostTries && Contains(text, "XPC_ERROR");
        Line line;
        line.Text(" ");
        line.Text(request.kind);
        line.Text(state != nullptr ? " pipeline made, ms" : " pipeline failed, ms");
        line.Decimal(elapsed / 1000000);
        line.Text(" try");
        line.Decimal(static_cast<uint64_t>(request.tries));
        if (request.descriptor != nullptr) WriteFormats(line, request.descriptor);
        line.Text(" libraries compiled");
        line.Decimal(__atomic_load_n(&compiled, __ATOMIC_RELAXED));
        Host::WriteMemory(line);
        line.Write();
        if (state == nullptr) {
            WriteError(text);
            for (unsigned int index = 0; !again && index < RecentSources; ++index)
                if (void* const source = __atomic_exchange_n(&recent[index], nullptr, __ATOMIC_ACQ_REL); source != nullptr) WriteSource(1000000 + index, source);
        }
        runtime.popPool(pool);
        return again;
    }

    static void RenderDone(StateRequest* request, void* state, void* error) {
        if (StateDone(*request, state, error)) {
            auto* const next = static_cast<StateRequest*>(Host::Allocate(sizeof(StateRequest)));
            if (next != nullptr) {
                Host::Sleep(2000000);
                *next = *request;
                ++next->tries;
                next->started = Host::Now();
                createRender(next->target, next->selector, next->descriptor, next);
                return;
            }
        }
        const auto* const handler = static_cast<const Block*>(request->handler);
        reinterpret_cast<void (*)(const void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, state, error);
        runtime.releaseBlock(handler);
        Send<void>(request->descriptor, "release");
    }

    static void ComputeDone(StateRequest* request, void* state, void* reflection, void* error) {
        StateDone(*request, state, error);
        const auto* const handler = static_cast<const Block*>(request->handler);
        reinterpret_cast<void (*)(const void*, void*, void*, void*)>(reinterpret_cast<uintptr_t>(handler->invoke))(handler, state, reflection, error);
        runtime.releaseBlock(handler);
    }

    static StateRequest* WatchState(void* handler, const void* invoke, const char* kind, void* target, void* selector, void* descriptor) {
        static constexpr BlockSize Size{0, sizeof(StateRequest)};
        auto* const request = handler != nullptr && __atomic_load_n(&tryingThread, __ATOMIC_ACQUIRE) != Host::Thread() ? static_cast<StateRequest*>(Host::Allocate(sizeof(StateRequest))) : nullptr;
        if (request != nullptr) *request = {MakeBlock(invoke, Size), runtime.copyBlock(handler), Host::Now(), kind, target, selector, descriptor, 1};
        return request;
    }

    static void CreateRenderState(void* target, void* selector, void* descriptor, void* handler) {
        void* const kept = Send<void*>(descriptor, "copy");
        StateRequest* const request = WatchState(handler, reinterpret_cast<const void*>(RenderDone), "render", target, selector, kept);
        if (request == nullptr) Send<void>(kept, "release");
        createRender(target, selector, descriptor, request != nullptr ? request : handler);
    }

    static void CreateComputeState(void* target, void* selector, void* descriptor, uint64_t options, void* handler) {
        StateRequest* const request = WatchState(handler, reinterpret_cast<const void*>(ComputeDone), "compute", target, selector, nullptr);
        createCompute(target, selector, descriptor, options, request != nullptr ? request : handler);
    }
};

}
