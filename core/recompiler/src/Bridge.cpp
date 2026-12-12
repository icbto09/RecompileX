#include "rx/Bridge.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rx {
namespace {

std::shared_mutex& HostMutex() {
    static std::shared_mutex mutex;
    return mutex;
}

std::unordered_map<std::uint64_t, GuestFunction>& HostTable() {
    static std::unordered_map<std::uint64_t, GuestFunction> table;
    return table;
}

struct GuestModule {
    GuestFunction (*lookup)(std::uint64_t);
    const std::uint64_t* base;
};

std::vector<GuestModule>& GuestModules() {
    static std::vector<GuestModule> modules;
    return modules;
}

constexpr std::size_t ThreadStackBytes = 1 << 20;

struct ThreadState {
    GuestContext context{};
    std::unique_ptr<std::uint8_t[]> stack;
};

thread_local GuestContext* current = nullptr;
thread_local std::unique_ptr<ThreadState> owned;

}

namespace {

std::unordered_map<std::string, AggregateParts>& AggregateTable() {
    static std::unordered_map<std::string, AggregateParts> table;
    return table;
}

}

void RegisterAggregateClasses(const AggregateClass* table, std::size_t count) {
    std::unique_lock lock(HostMutex());
    for (std::size_t index = 0; index < count; ++index) AggregateTable()[table[index].name] = AggregateParts{table[index].first, table[index].second};
}

AggregateParts LookupAggregate(const char* name, std::size_t size) {
    {
        std::shared_lock lock(HostMutex());
        if (const auto found = AggregateTable().find(name); found != AggregateTable().end()) return found->second;
    }
    std::fprintf(stderr, "rx: no System V classification for the %zu-byte type %s passed by value\n", size, name);
    std::abort();
}

void RegisterGuestModule(GuestFunction (*lookup)(std::uint64_t), const std::uint64_t* base) {
    std::unique_lock lock(HostMutex());
    GuestModules().push_back({lookup, base});
}

std::uint64_t ModuleBaseOf(std::uint64_t address) {
    std::shared_lock lock(HostMutex());
    std::uint64_t best = 0;
    for (const auto& module : GuestModules()) {
        if (*module.base <= address && *module.base > best) best = *module.base;
    }
    return best;
}

GuestFunction FindGuest(std::uint64_t address) {
    std::shared_lock lock(HostMutex());
    for (const auto& module : GuestModules()) {
        if (const GuestFunction function = module.lookup(address); function != nullptr) return function;
    }
    return nullptr;
}

GuestFunction HostLookup(std::uint64_t address) {
    std::shared_lock lock(HostMutex());
    for (const auto& module : GuestModules()) {
        if (const GuestFunction function = module.lookup(address); function != nullptr) return function;
    }
    const auto found = HostTable().find(address);
    return found == HostTable().end() ? nullptr : found->second;
}

void RegisterHost(std::uint64_t address, GuestFunction bridge) {
    std::unique_lock lock(HostMutex());
    HostTable()[address] = bridge;
}

GuestContext* CurrentContext() {
    if (current == nullptr) {
        owned = std::make_unique<ThreadState>();
        owned->stack = std::make_unique<std::uint8_t[]>(ThreadStackBytes);
        owned->context.mxcsr = 0x1F80;
        owned->context.x87Control = 0x37F;
        owned->context.gpr[Rsp] = (reinterpret_cast<std::uint64_t>(owned->stack.get()) + ThreadStackBytes) & ~std::uint64_t{15};
        current = &owned->context;
    }
    return current;
}

void SetCurrentContext(GuestContext* context) {
    current = context;
}

void CallGuestFunction(GuestContext* context, std::uint64_t target) {
    GuestContext* const previous = current;
    current = context;
    const GuestFunction function = HostLookup(target);
    if (function == nullptr) UnknownTarget(context, 0, target);
    function(context);
    current = previous;
}

std::mutex& CallbackMutex() {
    static std::mutex mutex;
    return mutex;
}

void VariadicFloatsUnsupported(GuestContext* context, std::uint64_t function) {
    std::fprintf(stderr, "rx: the native variadic function at 0x%llx has no va_list counterpart and was passed floating-point arguments\n",
        static_cast<unsigned long long>(function));
    UnknownTarget(context, 0, function);
}

void CallbackPoolExhausted(const char* signature) {
    std::fprintf(stderr, "rx: more than %zu distinct guest callbacks of type %s\n", CallbackSlots, signature);
    std::abort();
}

double F80ToDouble(const std::uint8_t* bytes) {
    std::uint64_t mantissa;
    std::uint16_t top;
    std::memcpy(&mantissa, bytes, 8);
    std::memcpy(&top, bytes + 8, 2);
    const bool negative = (top & 0x8000) != 0;
    const int exponent = top & 0x7FFF;
    double value;
    if (exponent == 0x7FFF) {
        if ((mantissa << 1) == 0) {
            value = HUGE_VAL;
        } else {
            const std::uint64_t bits = 0x7FF8000000000000ull | ((mantissa >> 11) & 0x000FFFFFFFFFFFFFull);
            value = std::bit_cast<double>(bits);
        }
    } else if (mantissa == 0) {
        value = 0.0;
    } else {
        value = std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63 + (exponent == 0 ? 1 : 0));
    }
    return negative ? -value : value;
}

void DoubleToF80(double value, std::uint8_t* bytes) {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    const std::uint16_t sign = static_cast<std::uint16_t>((bits >> 48) & 0x8000);
    int exponent = static_cast<int>((bits >> 52) & 0x7FF);
    std::uint64_t fraction = bits & 0x000FFFFFFFFFFFFFull;
    std::uint64_t mantissa = 0;
    std::uint16_t top = sign;
    if (exponent == 0x7FF) {
        mantissa = 0x8000000000000000ull | (fraction << 11);
        top |= 0x7FFF;
    } else if (exponent != 0 || fraction != 0) {
        if (exponent == 0) {
            exponent = 1;
            while ((fraction & 0x0010000000000000ull) == 0) {
                fraction <<= 1;
                --exponent;
            }
            fraction &= 0x000FFFFFFFFFFFFFull;
        }
        mantissa = 0x8000000000000000ull | (fraction << 11);
        top |= static_cast<std::uint16_t>(exponent - 1023 + 16383);
    }
    std::memcpy(bytes, &mantissa, 8);
    std::memcpy(bytes + 8, &top, 2);
}

}
