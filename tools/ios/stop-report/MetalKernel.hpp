#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class MetalKernel {
public:
    struct Shape {
        uint64_t inputBytes;
        uint64_t outputBytes;
        uint64_t groups;
        uint64_t threads;
    };

    template <typename Fill, typename Read>
    static bool Run(const char* source, Shape shape, Fill&& fill, Read&& read) {
        const auto findClass = reinterpret_cast<void* (*)(const char*)>(Host::Find("objc_getClass"));
        const auto createDevice = reinterpret_cast<void* (*)()>(Host::Find("MTLCreateSystemDefaultDevice"));
        const auto push = reinterpret_cast<void* (*)()>(Host::Find("objc_autoreleasePoolPush"));
        const auto pop = reinterpret_cast<void (*)(void*)>(Host::Find("objc_autoreleasePoolPop"));
        send = Host::Find("objc_msgSend");
        findSelector = reinterpret_cast<void* (*)(const char*)>(Host::Find("sel_registerName"));
        if (send == nullptr || findSelector == nullptr || findClass == nullptr || createDevice == nullptr || push == nullptr || pop == nullptr) return false;
        void* const device = createDevice();
        if (device == nullptr) return false;
        void* const pool = push();
        bool completed = false;
        void* error = nullptr;
        void* const options = Send<void*>(findClass("MTLCompileOptions"), "new");
        Send<void>(options, "setMathMode:", int64_t{0});
        void* const library = Send<void*>(device, "newLibraryWithSource:options:error:", Send<void*>(findClass("NSString"), "stringWithUTF8String:", source), options, &error);
        if (library == nullptr) WriteError(error);
        void* const function = library != nullptr ? Send<void*>(library, "newFunctionWithName:", Send<void*>(findClass("NSString"), "stringWithUTF8String:", static_cast<const char*>("main0"))) : nullptr;
        void* const state = function != nullptr ? Send<void*>(device, "newComputePipelineStateWithFunction:error:", function, static_cast<void*>(nullptr)) : nullptr;
        void* const input = Send<void*>(device, "newBufferWithLength:options:", shape.inputBytes, uint64_t{0});
        void* const output = Send<void*>(device, "newBufferWithLength:options:", shape.outputBytes, uint64_t{0});
        void* const queue = Send<void*>(device, "newCommandQueue");
        if (state != nullptr && input != nullptr && output != nullptr && queue != nullptr) {
            auto* const inputs = Send<uint32_t*>(input, "contents");
            fill(inputs);
            void* const commands = Send<void*>(queue, "commandBuffer");
            void* const encoder = Send<void*>(commands, "computeCommandEncoder");
            Send<void>(encoder, "setComputePipelineState:", state);
            Send<void>(encoder, "setBuffer:offset:atIndex:", input, uint64_t{0}, uint64_t{0});
            Send<void>(encoder, "setBuffer:offset:atIndex:", output, uint64_t{0}, uint64_t{1});
            Send<void>(encoder, "dispatchThreadgroups:threadsPerThreadgroup:", Size{shape.groups, 1, 1}, Size{shape.threads, 1, 1});
            Send<void>(encoder, "endEncoding");
            Send<void>(commands, "commit");
            Send<void>(commands, "waitUntilCompleted");
            constexpr uint64_t Completed = 4;
            completed = Send<uint64_t>(commands, "status") == Completed;
            if (completed) read(static_cast<const uint32_t*>(inputs), Send<const uint32_t*>(output, "contents"));
        }
        void* const made[] = {queue, output, input, state, function, library, options};
        for (void* const object : made)
            if (object != nullptr) Send<void>(object, "release");
        pop(pool);
        return completed;
    }

private:
    struct Size {
        uint64_t width;
        uint64_t height;
        uint64_t depth;
    };

    static inline void* send = nullptr;
    static inline void* (*findSelector)(const char*) = nullptr;

    template <typename Value, typename... Arguments>
    static Value Send(void* object, const char* selector, Arguments... arguments) {
        return reinterpret_cast<Value (*)(void*, void*, Arguments...)>(send)(object, findSelector(selector), arguments...);
    }

    static void WriteError(void* error) {
        void* const text = error != nullptr ? Send<void*>(error, "localizedDescription") : nullptr;
        const char* const letters = text != nullptr ? Send<const char*>(text, "UTF8String") : nullptr;
        char part[600] = {};
        for (int index = 0; letters != nullptr && index < 599 && letters[index] != 0; ++index) part[index] = letters[index] == '\n' ? ' ' : letters[index];
        typename Host::Line line;
        line.Text(" kernel error ");
        line.Text(part);
        line.Write();
    }
};

}
