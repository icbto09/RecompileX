#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class HalfMath {
public:
    static bool Offer() {
        const Result result = Measure();
        Line line;
        line.Text(" half math results");
        line.Decimal(result.compared);
        line.Text(" that differ");
        line.Decimal(result.different);
        if (result.different != 0) {
            line.Text(" first");
            line.Decimal(result.operation);
            line.Text(" of");
            for (const uint32_t input : result.inputs) line.Hex(input);
            line.Text(" expected");
            line.Hex(result.expected);
            line.Text(" but was");
            line.Hex(result.actual);
        }
        line.Write();
        const bool offered = result.compared != 0 && result.different == 0 && Host::RedirectLookup(reinterpret_cast<const void*>(Lookup));
        line.Text(offered ? " half math offered to the driver" : " half math not offered to the driver");
        line.Write();
        return offered;
    }

    static uint32_t Fused(uint32_t left, uint32_t right, uint32_t added) {
        const Fixed product = Multiply(Exact(left), Exact(right));
        const Fixed sum = Add(product, Exact(added));
        return Round(sum);
    }

    static uint32_t Narrow(uint32_t bits) {
        const int exponent = static_cast<int>(bits >> 23 & 255);
        const uint64_t digits = (bits & 0x7fffff) | (exponent != 0 ? 0x800000 : 0);
        const int shift = exponent - SmallestSingle;
        if (shift < 0) return bits >> 16 & 0x8000;
        return Round({static_cast<unsigned __int128>(digits) << shift, bits >> 31 != 0});
    }

    static uint32_t Widen(uint32_t half) {
        uint32_t digits = half & 0x3ff;
        uint32_t exponent = half >> 10 & 31;
        const uint32_t sign = (half & 0x8000) << 16;
        if (exponent == 31) return sign | 0x7f800000 | digits << 13;
        if (exponent == 0) {
            if (digits == 0) return sign;
            exponent = 1;
            uint32_t moved = 0;
            while ((digits & 0x400) == 0) digits <<= 1, ++moved;
            return sign | (exponent + 112 - moved) << 23 | (digits & 0x3ff) << 13;
        }
        return sign | (exponent + 112) << 23 | digits << 13;
    }

private:
    using Line = typename Host::Line;

    struct Fixed {
        unsigned __int128 size;
        bool negative;
    };
    struct Result {
        uint64_t compared;
        uint64_t different;
        uint64_t operation;
        uint32_t inputs[3];
        uint32_t expected;
        uint32_t actual;
    };
    struct Size {
        uint64_t width;
        uint64_t height;
        uint64_t depth;
    };
    struct Properties {
        uint32_t type;
        uint32_t padding;
        Properties* next;
        uint32_t denormIndependence;
        uint32_t roundingIndependence;
        uint32_t keepsSpecial[3];
        uint32_t keepsDenormals[3];
    };

    static constexpr int SmallestSingle = 127 + 23 - 48;
    static constexpr uint32_t Rows = 16384;
    static constexpr uint32_t RowInputs = 4;
    static constexpr uint32_t RowResults = 8;
    static constexpr uint32_t Group = 32;
    static constexpr uint32_t Special[] = {0x0000, 0x8000, 0x0001, 0x8001, 0x0002, 0x0200, 0x83ff, 0x03ff, 0x0400, 0x8400, 0x0401, 0x07ff, 0x0800, 0x1400, 0x1401, 0x2e66,
        0x3555, 0x37ff, 0x3800, 0x3801, 0x3bff, 0x3c00, 0xbc00, 0x3c01, 0x4248, 0x7800, 0x7bff, 0xfbff, 0x0a00, 0x1bff, 0x9400, 0x2000};
    static constexpr char Source[] = "#include <metal_stdlib>\nusing namespace metal;\n"
        "kernel void main0(device const uint4* input [[buffer(0)]], device uint* output [[buffer(1)]], uint at [[thread_position_in_grid]])\n{\n"
        "    const uint4 row = input[at];\n    const half2 a = as_type<half2>(row.x);\n    const half2 b = as_type<half2>(row.y);\n    const half2 c = as_type<half2>(row.z);\n"
        "    const float2 wide = float2(a);\n    device uint* const results = output + at * 8u;\n"
        "    results[0] = as_type<uint>(fma(a, b, c));\n    results[1] = as_type<uint>(fma(half2(1.0h), a, b));\n    results[2] = as_type<uint>(fma(a, b, half2(-0.0h)));\n"
        "    results[3] = as_type<uint>(half2(half(as_type<float>(row.w)), 0.0h));\n    results[4] = as_type<uint>(wide.x);\n    results[5] = as_type<uint>(wide.y);\n}\n";

    static inline void* send = nullptr;
    static inline void* (*findSelector)(const char*) = nullptr;
    static inline void* (*instanceLookup)(void*, const char*) = nullptr;
    static inline void (*properties)(void*, Properties*) = nullptr;

    static bool Finite(uint32_t half) { return (half >> 10 & 31) != 31; }

    static Fixed Exact(uint32_t half) {
        const uint32_t exponent = half >> 10 & 31;
        const uint64_t digits = (half & 0x3ff) | (exponent != 0 ? 0x400 : 0);
        return {static_cast<unsigned __int128>(digits) << (exponent != 0 ? exponent - 1 : 0) << 24, (half & 0x8000) != 0};
    }

    static Fixed Multiply(Fixed left, Fixed right) {
        return {(left.size >> 24) * (right.size >> 24), left.negative != right.negative};
    }

    static Fixed Add(Fixed left, Fixed right) {
        if (left.negative == right.negative) return {left.size + right.size, left.negative};
        if (left.size == right.size) return {0, false};
        return left.size > right.size ? Fixed{left.size - right.size, left.negative} : Fixed{right.size - left.size, right.negative};
    }

    static uint32_t Round(Fixed value) {
        const uint32_t sign = value.negative ? 0x8000 : 0;
        int top = -1;
        for (unsigned __int128 rest = value.size; rest != 0; rest >>= 1) ++top;
        const bool normal = top >= 48 - 14;
        const int shift = normal ? top - 10 : 24;
        uint64_t digits = static_cast<uint64_t>(value.size >> shift);
        const unsigned __int128 rest = value.size - (static_cast<unsigned __int128>(digits) << shift);
        const unsigned __int128 half = static_cast<unsigned __int128>(1) << (shift - 1);
        if (rest > half || (rest == half && (digits & 1) != 0)) ++digits;
        const uint64_t bits = normal ? (static_cast<uint64_t>(top - 48 + 14) << 10) + digits : digits;
        return sign | (bits >= 0x7c00 ? 0x7c00 : static_cast<uint32_t>(bits));
    }

    static uint32_t Scatter(uint32_t value) {
        value = (value ^ value >> 15) * 0x2c1b3c6d;
        value = (value ^ value >> 12) * 0x297a2d39;
        return value ^ value >> 15;
    }

    static uint32_t Input(uint32_t row, uint32_t place) {
        constexpr uint32_t Count = sizeof(Special) / sizeof(Special[0]);
        const uint32_t random = Scatter(row * 4 + place + 1);
        if (place == 3) return (random & 0x807fffff) | (102 + (random >> 23 & 255) % 43) << 23;
        if (row >= Rows / 2) return random;
        const uint32_t low = place == 0 ? row : place == 1 ? row / Count : random;
        return Special[low % Count] | Special[(random >> 8) % Count] << 16;
    }

    template <typename Value, typename... Arguments>
    static Value Send(void* object, const char* selector, Arguments... arguments) {
        return reinterpret_cast<Value (*)(void*, void*, Arguments...)>(send)(object, findSelector(selector), arguments...);
    }

    static Result Measure() {
        const auto findClass = reinterpret_cast<void* (*)(const char*)>(Host::Find("objc_getClass"));
        const auto createDevice = reinterpret_cast<void* (*)()>(Host::Find("MTLCreateSystemDefaultDevice"));
        const auto push = reinterpret_cast<void* (*)()>(Host::Find("objc_autoreleasePoolPush"));
        const auto pop = reinterpret_cast<void (*)(void*)>(Host::Find("objc_autoreleasePoolPop"));
        send = Host::Find("objc_msgSend");
        findSelector = reinterpret_cast<void* (*)(const char*)>(Host::Find("sel_registerName"));
        if (send == nullptr || findSelector == nullptr || findClass == nullptr || createDevice == nullptr || push == nullptr || pop == nullptr) return {};
        void* const device = createDevice();
        if (device == nullptr) return {};
        void* const pool = push();
        Result result{};
        void* error = nullptr;
        void* const options = Send<void*>(findClass("MTLCompileOptions"), "new");
        Send<void>(options, "setMathMode:", int64_t{0});
        void* const library = Send<void*>(device, "newLibraryWithSource:options:error:", Send<void*>(findClass("NSString"), "stringWithUTF8String:", static_cast<const char*>(Source)), options, &error);
        if (library == nullptr) WriteError(error);
        void* const function = library != nullptr ? Send<void*>(library, "newFunctionWithName:", Send<void*>(findClass("NSString"), "stringWithUTF8String:", static_cast<const char*>("main0"))) : nullptr;
        void* const state = function != nullptr ? Send<void*>(device, "newComputePipelineStateWithFunction:error:", function, static_cast<void*>(nullptr)) : nullptr;
        void* const input = Send<void*>(device, "newBufferWithLength:options:", uint64_t{Rows} * RowInputs * 4, uint64_t{0});
        void* const output = Send<void*>(device, "newBufferWithLength:options:", uint64_t{Rows} * RowResults * 4, uint64_t{0});
        void* const queue = Send<void*>(device, "newCommandQueue");
        if (state != nullptr && input != nullptr && output != nullptr && queue != nullptr) {
            auto* const inputs = Send<uint32_t*>(input, "contents");
            for (uint32_t row = 0; row < Rows; ++row)
                for (uint32_t place = 0; place < RowInputs; ++place) inputs[row * RowInputs + place] = Input(row, place);
            void* const commands = Send<void*>(queue, "commandBuffer");
            void* const encoder = Send<void*>(commands, "computeCommandEncoder");
            Send<void>(encoder, "setComputePipelineState:", state);
            Send<void>(encoder, "setBuffer:offset:atIndex:", input, uint64_t{0}, uint64_t{0});
            Send<void>(encoder, "setBuffer:offset:atIndex:", output, uint64_t{0}, uint64_t{1});
            Send<void>(encoder, "dispatchThreadgroups:threadsPerThreadgroup:", Size{Rows / Group, 1, 1}, Size{Group, 1, 1});
            Send<void>(encoder, "endEncoding");
            Send<void>(commands, "commit");
            Send<void>(commands, "waitUntilCompleted");
            constexpr uint64_t Completed = 4;
            if (Send<uint64_t>(commands, "status") == Completed) Compare(result, inputs, Send<const uint32_t*>(output, "contents"));
        }
        void* const made[] = {queue, output, input, state, function, library, options};
        for (void* const object : made)
            if (object != nullptr) Send<void>(object, "release");
        pop(pool);
        return result;
    }

    static void WriteError(void* error) {
        void* const text = error != nullptr ? Send<void*>(error, "localizedDescription") : nullptr;
        const char* const letters = text != nullptr ? Send<const char*>(text, "UTF8String") : nullptr;
        char part[600] = {};
        for (int index = 0; letters != nullptr && index < 599 && letters[index] != 0; ++index) part[index] = letters[index] == '\n' ? ' ' : letters[index];
        Line line;
        line.Text(" half math error ");
        line.Text(part);
        line.Write();
    }

    static void Expect(Result& result, uint64_t operation, const uint32_t* row, uint32_t expected, uint32_t actual) {
        ++result.compared;
        if (expected == actual || result.different++ != 0) return;
        result.operation = operation;
        for (int place = 0; place < 3; ++place) result.inputs[place] = row[place];
        if (operation == 3) result.inputs[0] = row[3];
        result.expected = expected;
        result.actual = actual;
    }

    static void Compare(Result& result, const uint32_t* inputs, const uint32_t* outputs) {
        constexpr uint32_t One = 0x3c00;
        constexpr uint32_t NegativeZero = 0x8000;
        for (uint32_t row = 0; row < Rows; ++row, inputs += RowInputs, outputs += RowResults) {
            for (uint32_t lane = 0; lane < 2; ++lane) {
                const uint32_t shift = lane * 16;
                const uint32_t a = inputs[0] >> shift & 0xffff;
                const uint32_t b = inputs[1] >> shift & 0xffff;
                const uint32_t c = inputs[2] >> shift & 0xffff;
                if (!Finite(a)) continue;
                Expect(result, 4 + lane, inputs, Widen(a), outputs[4 + lane]);
                if (!Finite(b)) continue;
                Expect(result, 1, inputs, Fused(One, a, b), outputs[1] >> shift & 0xffff);
                Expect(result, 2, inputs, Fused(a, b, NegativeZero), outputs[2] >> shift & 0xffff);
                if (Finite(c)) Expect(result, 0, inputs, Fused(a, b, c), outputs[0] >> shift & 0xffff);
            }
            Expect(result, 3, inputs, Narrow(inputs[3]), outputs[3] & 0xffff);
        }
    }

    static bool Same(const char* left, const char* right) {
        for (; *left == *right; ++left, ++right)
            if (*left == 0) return true;
        return false;
    }

    static void ReadProperties(void* physical, Properties* chain) {
        constexpr uint32_t FloatControls = 1000197000;
        constexpr uint32_t Every = 1;
        properties(physical, chain);
        for (Properties* at = chain; at != nullptr; at = at->next) {
            if (at->type != FloatControls) continue;
            at->denormIndependence = Every;
            at->keepsDenormals[0] = 1;
        }
    }

    static void* InstanceLookup(void* instance, const char* name) {
        void* const found = instanceLookup(instance, name);
        if (found == nullptr || name == nullptr) return found;
        if (!Same(name, "vkGetPhysicalDeviceProperties2") && !Same(name, "vkGetPhysicalDeviceProperties2KHR")) return Host::Wrap(name, found);
        properties = reinterpret_cast<void (*)(void*, Properties*)>(found);
        return reinterpret_cast<void*>(ReadProperties);
    }

    static void* Lookup(void* library, const char* name) {
        void* const found = Host::Lookup(library, name);
        if (found == nullptr || name == nullptr || !Same(name, "vkGetInstanceProcAddr")) return found;
        instanceLookup = reinterpret_cast<void* (*)(void*, const char*)>(found);
        return reinterpret_cast<void*>(InstanceLookup);
    }
};

}
