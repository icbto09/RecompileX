#ifndef CORE_RECOMPILER_INCLUDE_RX_BRIDGE_HPP
#define CORE_RECOMPILER_INCLUDE_RX_BRIDGE_HPP

#include "rx/Runtime.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>

namespace rx {

enum class ArgumentClass { None, Integer, Sse, Memory, Indirect, X87 };

template <typename T>
struct GuestAggregate;

template <typename T>
concept ClassifiedAggregate = requires { GuestAggregate<T>::parts[0]; };

template <typename T>
inline constexpr bool IsFunctionPointer = std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>;

template <typename T>
inline constexpr bool TrivialForCalls = std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>;

template <typename T>
consteval ArgumentClass ClassOf() {
    if constexpr (std::is_same_v<T, void>) return ArgumentClass::None;
    else if constexpr (std::is_reference_v<T>) return ArgumentClass::Integer;
    else if constexpr (std::is_same_v<T, long double>) return ArgumentClass::X87;
    else if constexpr (std::is_floating_point_v<T>) return ArgumentClass::Sse;
    else if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || std::is_pointer_v<T> || std::is_null_pointer_v<T>) return ArgumentClass::Integer;
    else if constexpr (std::is_class_v<T> || std::is_union_v<T>) {
        if constexpr (!TrivialForCalls<T>) return ArgumentClass::Indirect;
        else if constexpr (sizeof(T) > 16) return ArgumentClass::Memory;
        else return ArgumentClass::Integer;
    } else return ArgumentClass::Memory;
}

template <typename T>
inline constexpr bool IsSmallAggregate = (std::is_class_v<T> || std::is_union_v<T>) && ClassOf<T>() == ArgumentClass::Integer;

template <typename T>
inline constexpr bool UsesHiddenResult = ClassOf<T>() == ArgumentClass::Memory || ClassOf<T>() == ArgumentClass::Indirect;

using AggregateParts = std::array<ArgumentClass, 2>;

struct AggregateClass {
    const char* name;
    ArgumentClass first;
    ArgumentClass second;
};

void RegisterAggregateClasses(const AggregateClass* table, std::size_t count);
AggregateParts LookupAggregate(const char* name, std::size_t size);

template <typename T>
const AggregateParts& PartsOf() {
    if constexpr (ClassifiedAggregate<T>) {
        static constexpr AggregateParts parts{GuestAggregate<T>::parts[0], sizeof(T) > 8 ? GuestAggregate<T>::parts[1] : ArgumentClass::None};
        return parts;
    } else {
        static const AggregateParts parts = LookupAggregate(typeid(T).name(), sizeof(T));
        return parts;
    }
}

inline unsigned CountParts(const AggregateParts& parts, ArgumentClass wanted) {
    return (parts[0] == wanted ? 1u : 0u) + (parts[1] == wanted ? 1u : 0u);
}

inline constexpr int IntegerArgumentRegisters[6] = {Rdi, Rsi, Rdx, Rcx, R8, R9};

double F80ToDouble(const std::uint8_t* bytes);
void DoubleToF80(double value, std::uint8_t* bytes);

GuestFunction FindGuest(std::uint64_t address);
GuestContext* CurrentContext();
void SetCurrentContext(GuestContext* context);
void RegisterHost(std::uint64_t address, GuestFunction bridge);
void CallGuestFunction(GuestContext* context, std::uint64_t target);
[[noreturn]] void CallbackPoolExhausted(const char* signature);

inline void PushX87(GuestContext* context, double value) {
    const unsigned top = (context->x87Top - 1u) & 7u;
    context->x87Top = static_cast<std::uint16_t>(top);
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~0x3800u) | (top << 11));
    context->x87Tag = static_cast<std::uint16_t>(context->x87Tag & ~(3u << (2 * top)));
    std::memset(context->x87[top], 0, 16);
    DoubleToF80(value, context->x87[top]);
}

inline double PopX87(GuestContext* context) {
    const unsigned top = context->x87Top & 7u;
    const double value = F80ToDouble(context->x87[top]);
    context->x87Tag = static_cast<std::uint16_t>(context->x87Tag | (3u << (2 * top)));
    context->x87Top = static_cast<std::uint16_t>((top + 1u) & 7u);
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~0x3800u) | (((top + 1u) & 7u) << 11));
    return value;
}

struct ArgumentReader {
    GuestContext* context;
    unsigned gpr = 0;
    unsigned sse = 0;
    std::uint64_t stack;

    explicit ArgumentReader(GuestContext* guest) : context(guest), stack(guest->gpr[Rsp] + 8) {}

    std::uint64_t NextInteger() {
        if (gpr < 6) return context->gpr[IntegerArgumentRegisters[gpr++]];
        const std::uint64_t value = Load<std::uint64_t>(stack);
        stack += 8;
        return value;
    }

    std::uint64_t NextSse() {
        if (sse < 8) {
            std::uint64_t value;
            std::memcpy(&value, context->vector[sse++], sizeof(value));
            return value;
        }
        const std::uint64_t value = Load<std::uint64_t>(stack);
        stack += 8;
        return value;
    }

    std::uint64_t NextMemory(std::size_t size, std::size_t alignment) {
        const std::size_t align = alignment < 8 ? 8 : alignment;
        stack = (stack + align - 1) & ~static_cast<std::uint64_t>(align - 1);
        const std::uint64_t address = stack;
        stack += (size + 7) & ~static_cast<std::size_t>(7);
        return address;
    }

    template <typename T>
    T Next();
};

template <typename T>
T FromBits(std::uint64_t bits) {
    if constexpr (std::is_same_v<T, bool>) {
        return static_cast<std::uint8_t>(bits) != 0;
    } else {
        T value;
        std::memcpy(&value, &bits, sizeof(T));
        return value;
    }
}

template <typename T>
std::uint64_t ToBits(T value) {
    if constexpr (std::is_same_v<T, bool>) {
        return value ? 1 : 0;
    } else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) {
        return static_cast<std::uint64_t>(static_cast<std::int64_t>(value));
    } else if constexpr (std::is_enum_v<T>) {
        return ToBits(static_cast<std::underlying_type_t<T>>(value));
    } else {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(T));
        return bits;
    }
}

template <typename Signature>
struct CallbackPool;

template <typename T>
T ConvertFunctionPointer(std::uint64_t address);

template <typename T>
T ArgumentReader::Next() {
    constexpr ArgumentClass kind = ClassOf<T>();
    if constexpr (std::is_reference_v<T>) {
        return static_cast<T>(*reinterpret_cast<std::remove_reference_t<T>*>(NextInteger()));
    } else if constexpr (kind == ArgumentClass::Indirect) {
        return T(std::move(*reinterpret_cast<T*>(NextInteger())));
    } else if constexpr (IsFunctionPointer<T>) {
        return ConvertFunctionPointer<T>(NextInteger());
    } else if constexpr (kind == ArgumentClass::Integer && !IsSmallAggregate<T>) {
        return FromBits<T>(NextInteger());
    } else if constexpr (kind == ArgumentClass::Sse) {
        return FromBits<T>(NextSse());
    } else if constexpr (kind == ArgumentClass::X87) {
        const std::uint64_t address = NextMemory(16, 16);
        return static_cast<T>(F80ToDouble(reinterpret_cast<const std::uint8_t*>(address)));
    } else if constexpr (IsSmallAggregate<T>) {
        const auto& parts = PartsOf<T>();
        const unsigned integers = CountParts(parts, ArgumentClass::Integer);
        const unsigned vectors = CountParts(parts, ArgumentClass::Sse);
        if (gpr + integers > 6 || sse + vectors > 8) {
            T value;
            std::memcpy(&value, reinterpret_cast<const void*>(NextMemory(sizeof(T), alignof(T))), sizeof(T));
            return value;
        }
        std::uint64_t words[2] = {0, 0};
        for (int index = 0; index < 2; ++index) {
            if (parts[index] == ArgumentClass::Integer) words[index] = NextInteger();
            else if (parts[index] == ArgumentClass::Sse) words[index] = NextSse();
        }
        T value;
        std::memcpy(&value, words, sizeof(T));
        return value;
    } else {
        T value;
        std::memcpy(&value, reinterpret_cast<const void*>(NextMemory(sizeof(T), alignof(T))), sizeof(T));
        return value;
    }
}

template <typename T>
void WriteReturn(GuestContext* context, const std::remove_reference_t<T>& value, std::uint64_t hidden) {
    constexpr ArgumentClass kind = ClassOf<T>();
    if constexpr (std::is_reference_v<T>) {
        context->gpr[Rax] = reinterpret_cast<std::uint64_t>(&value);
    } else if constexpr (kind == ArgumentClass::Integer && !IsSmallAggregate<T>) {
        context->gpr[Rax] = ToBits<T>(value);
    } else if constexpr (kind == ArgumentClass::Sse) {
        std::memset(context->vector[0], 0, 16);
        std::memcpy(context->vector[0], &value, sizeof(T));
    } else if constexpr (IsSmallAggregate<T>) {
        const auto& parts = PartsOf<T>();
        std::uint64_t words[2] = {0, 0};
        std::memcpy(words, &value, sizeof(T));
        int integer = 0;
        int vector = 0;
        constexpr int IntegerReturns[2] = {Rax, Rdx};
        for (int index = 0; index < 2; ++index) {
            if (parts[index] == ArgumentClass::Integer) {
                context->gpr[IntegerReturns[integer++]] = words[index];
            } else if (parts[index] == ArgumentClass::Sse) {
                std::memset(context->vector[vector], 0, 16);
                std::memcpy(context->vector[vector++], &words[index], 8);
            }
        }
    } else if constexpr (kind == ArgumentClass::Memory) {
        std::memcpy(reinterpret_cast<void*>(hidden), &value, sizeof(T));
        context->gpr[Rax] = hidden;
    } else {
        PushX87(context, static_cast<double>(value));
    }
}

template <typename R, typename Call>
void InvokeAndReturn(GuestContext* context, std::uint64_t hidden, Call&& call) {
    if constexpr (std::is_void_v<R>) {
        call();
    } else if constexpr (ClassOf<R>() == ArgumentClass::Indirect) {
        new (reinterpret_cast<void*>(hidden)) R(call());
        context->gpr[Rax] = hidden;
    } else {
        decltype(auto) result = call();
        WriteReturn<R>(context, result, hidden);
    }
}

template <typename T>
struct FunctionTraits;

template <typename R, typename... Args>
struct FunctionTraits<R (*)(Args...)> {
    using Return = R;
    using Arguments = std::tuple<Args...>;
    using Signature = R(Args...);
};

template <typename R, typename... Args>
struct FunctionTraits<R (*)(Args...) noexcept> : FunctionTraits<R (*)(Args...)> {};

template <auto Function, typename... Args>
void BridgeCall(GuestContext* context, std::tuple<Args...>*) {
    using R = typename FunctionTraits<decltype(Function)>::Return;
    SetCurrentContext(context);
    ArgumentReader reader(context);
    std::uint64_t hidden = 0;
    if constexpr (UsesHiddenResult<R>) hidden = reader.NextInteger();
    std::tuple<Args...> arguments{reader.template Next<Args>()...};
    InvokeAndReturn<R>(context, hidden, [&]() -> decltype(auto) { return std::apply(Function, std::move(arguments)); });
    context->gpr[Rsp] += 8;
}

template <auto Function>
void Bridge(GuestContext* context) {
    using Arguments = typename FunctionTraits<decltype(Function)>::Arguments;
    BridgeCall<Function>(context, static_cast<Arguments*>(nullptr));
}

template <auto Function>
void RegisterBridge() {
    RegisterHost(reinterpret_cast<std::uint64_t>(Function), &Bridge<Function>);
}

struct GuestVaList {
    std::uint32_t gpOffset;
    std::uint32_t fpOffset;
    std::uint64_t overflowArea;
    std::uint64_t registerSaveArea;
};

static_assert(sizeof(GuestVaList) == 24);

class GuestVaReader {
public:
    explicit GuestVaReader(GuestVaList* list) : list_(list) {}

    template <typename T>
    T Next() {
        if constexpr (std::is_same_v<T, long double>) {
            list_->overflowArea = (list_->overflowArea + 15) & ~std::uint64_t{15};
            const double value = F80ToDouble(reinterpret_cast<const std::uint8_t*>(list_->overflowArea));
            list_->overflowArea += 16;
            return static_cast<T>(value);
        } else if constexpr (std::is_floating_point_v<T>) {
            std::uint64_t bits;
            if (list_->fpOffset < 176) {
                bits = Load<std::uint64_t>(list_->registerSaveArea + list_->fpOffset);
                list_->fpOffset += 16;
            } else {
                bits = Load<std::uint64_t>(list_->overflowArea);
                list_->overflowArea += 8;
            }
            return static_cast<T>(std::bit_cast<double>(bits));
        } else {
            static_assert(std::is_integral_v<T> || std::is_pointer_v<T> || std::is_enum_v<T>, "unsupported variadic argument type");
            std::uint64_t bits;
            if (list_->gpOffset < 48) {
                bits = Load<std::uint64_t>(list_->registerSaveArea + list_->gpOffset);
                list_->gpOffset += 8;
            } else {
                bits = Load<std::uint64_t>(list_->overflowArea);
                list_->overflowArea += 8;
            }
            return FromBits<T>(bits);
        }
    }

private:
    GuestVaList* list_;
};

struct GuestRegisterSaveArea {
    std::uint64_t gpr[6];
    std::uint8_t vector[8][16];
};

template <typename Tuple>
struct DropLast;

template <typename... Args>
struct DropLast<std::tuple<Args...>> {
    template <std::size_t... Index>
    static auto Make(std::index_sequence<Index...>) -> std::tuple<std::tuple_element_t<Index, std::tuple<Args...>>...>;
    using Type = decltype(Make(std::make_index_sequence<sizeof...(Args) - 1>{}));
};

template <auto Function, typename List, typename... Fixed>
void VariadicBridgeCall(GuestContext* context, std::tuple<Fixed...>*) {
    using R = typename FunctionTraits<decltype(Function)>::Return;
    SetCurrentContext(context);
    ArgumentReader reader(context);
    std::uint64_t hidden = 0;
    if constexpr (UsesHiddenResult<R>) hidden = reader.NextInteger();
    std::tuple<Fixed...> fixed{reader.template Next<Fixed>()...};
    GuestRegisterSaveArea save;
    for (int index = 0; index < 6; ++index) save.gpr[index] = context->gpr[IntegerArgumentRegisters[index]];
    for (int index = 0; index < 8; ++index) std::memcpy(save.vector[index], context->vector[index], 16);
    GuestVaList list{reader.gpr * 8, 48 + reader.sse * 16, reader.stack, reinterpret_cast<std::uint64_t>(&save)};
    auto arguments = std::tuple_cat(std::move(fixed), std::tuple<List>(reinterpret_cast<List>(&list)));
    InvokeAndReturn<R>(context, hidden, [&]() -> decltype(auto) { return std::apply(Function, std::move(arguments)); });
    context->gpr[Rsp] += 8;
}

template <auto Function>
void VariadicBridge(GuestContext* context) {
    using Arguments = typename FunctionTraits<decltype(Function)>::Arguments;
    using List = std::tuple_element_t<std::tuple_size_v<Arguments> - 1, Arguments>;
    static_assert(std::is_pointer_v<List> && sizeof(std::remove_pointer_t<List>) == sizeof(GuestVaList),
        "the last parameter of a variadic bridge target must point to a System V va_list");
    using Fixed = typename DropLast<Arguments>::Type;
    VariadicBridgeCall<Function, List>(context, static_cast<Fixed*>(nullptr));
}

[[noreturn]] void VariadicFloatsUnsupported(GuestContext* context, std::uint64_t function);

template <typename T>
struct VariadicTraits;

template <typename R, typename... Args>
struct VariadicTraits<R (*)(Args..., ...)> {
    using Return = R;
    using Arguments = std::tuple<Args...>;
};

template <typename R, typename... Args>
struct VariadicTraits<R (*)(Args..., ...) noexcept> : VariadicTraits<R (*)(Args..., ...)> {};

template <auto Function, typename... Fixed>
void VariadicForwardCall(GuestContext* context, std::tuple<Fixed...>*) {
    using R = typename VariadicTraits<decltype(Function)>::Return;
    if ((context->gpr[Rax] & 0xFF) != 0) VariadicFloatsUnsupported(context, reinterpret_cast<std::uint64_t>(Function));
    SetCurrentContext(context);
    ArgumentReader reader(context);
    std::uint64_t hidden = 0;
    if constexpr (UsesHiddenResult<R>) hidden = reader.NextInteger();
    std::tuple<Fixed...> fixed{reader.template Next<Fixed>()...};
    std::uint64_t extra[8];
    for (auto& value : extra) value = reader.NextInteger();
    const auto call = [&](auto&&... arguments) {
        return Function(std::forward<decltype(arguments)>(arguments)..., extra[0], extra[1], extra[2], extra[3], extra[4], extra[5], extra[6], extra[7]);
    };
    InvokeAndReturn<R>(context, hidden, [&]() -> decltype(auto) { return std::apply(call, std::move(fixed)); });
    context->gpr[Rsp] += 8;
}

template <auto Function>
void VariadicForward(GuestContext* context) {
    using Arguments = typename VariadicTraits<decltype(Function)>::Arguments;
    VariadicForwardCall<Function>(context, static_cast<Arguments*>(nullptr));
}

template <auto Function>
void RegisterVariadicForward() {
    RegisterHost(reinterpret_cast<std::uint64_t>(Function), &VariadicForward<Function>);
}

template <auto Function>
void RegisterVariadicBridge(std::uint64_t address) {
    RegisterHost(address, &VariadicBridge<Function>);
}

struct ArgumentWriter {
    GuestContext* context;
    unsigned gpr = 0;
    unsigned sse = 0;
    std::uint8_t* stack;

    void PutInteger(std::uint64_t value) {
        if (gpr < 6) {
            context->gpr[IntegerArgumentRegisters[gpr++]] = value;
            return;
        }
        std::memcpy(stack, &value, 8);
        stack += 8;
    }

    void PutSse(std::uint64_t value) {
        if (sse < 8) {
            std::memset(context->vector[sse], 0, 16);
            std::memcpy(context->vector[sse++], &value, 8);
            return;
        }
        std::memcpy(stack, &value, 8);
        stack += 8;
    }

    void PutMemory(const void* value, std::size_t size, std::size_t alignment) {
        const std::size_t align = alignment < 8 ? 8 : alignment;
        stack = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uint64_t>(stack) + align - 1) & ~static_cast<std::uint64_t>(align - 1));
        std::memcpy(stack, value, size);
        stack += (size + 7) & ~static_cast<std::size_t>(7);
    }

    template <typename T>
    void Put(const std::remove_reference_t<T>& value) {
        constexpr ArgumentClass kind = ClassOf<T>();
        if constexpr (std::is_reference_v<T> || kind == ArgumentClass::Indirect) {
            PutInteger(reinterpret_cast<std::uint64_t>(&value));
        } else if constexpr (kind == ArgumentClass::Integer && !IsSmallAggregate<T>) {
            PutInteger(ToBits<T>(value));
        } else if constexpr (kind == ArgumentClass::Sse) {
            PutSse(ToBits<T>(value));
        } else if constexpr (kind == ArgumentClass::X87) {
            std::uint8_t bytes[16] = {};
            DoubleToF80(static_cast<double>(value), bytes);
            PutMemory(bytes, 16, 16);
        } else if constexpr (IsSmallAggregate<T>) {
            const auto& parts = PartsOf<T>();
            const unsigned integers = CountParts(parts, ArgumentClass::Integer);
            const unsigned vectors = CountParts(parts, ArgumentClass::Sse);
            if (gpr + integers > 6 || sse + vectors > 8) {
                PutMemory(&value, sizeof(T), alignof(T));
                return;
            }
            std::uint64_t words[2] = {0, 0};
            std::memcpy(words, &value, sizeof(T));
            for (int index = 0; index < 2; ++index) {
                if (parts[index] == ArgumentClass::Integer) PutInteger(words[index]);
                else if (parts[index] == ArgumentClass::Sse) PutSse(words[index]);
            }
        } else {
            PutMemory(&value, sizeof(T), alignof(T));
        }
    }
};

template <typename T>
consteval std::size_t StackBytesOf() {
    if constexpr (std::is_reference_v<T> || ClassOf<T>() == ArgumentClass::Indirect) return 8;
    else if constexpr (ClassOf<T>() == ArgumentClass::Memory || ClassOf<T>() == ArgumentClass::X87 || IsSmallAggregate<T>) return ((sizeof(T) + 15) / 16) * 16 + 16;
    else return 8;
}

template <typename R>
R ReadReturn(GuestContext* context, std::uint64_t hidden) {
    constexpr ArgumentClass kind = ClassOf<R>();
    if constexpr (std::is_reference_v<R>) {
        return static_cast<R>(*reinterpret_cast<std::remove_reference_t<R>*>(context->gpr[Rax]));
    } else if constexpr (kind == ArgumentClass::Integer && !IsSmallAggregate<R>) {
        return FromBits<R>(context->gpr[Rax]);
    } else if constexpr (kind == ArgumentClass::Sse) {
        std::uint64_t bits;
        std::memcpy(&bits, context->vector[0], 8);
        return FromBits<R>(bits);
    } else if constexpr (IsSmallAggregate<R>) {
        const auto& parts = PartsOf<R>();
        std::uint64_t words[2] = {0, 0};
        int integer = 0;
        int vector = 0;
        constexpr int IntegerReturns[2] = {Rax, Rdx};
        for (int index = 0; index < 2; ++index) {
            if (parts[index] == ArgumentClass::Integer) words[index] = context->gpr[IntegerReturns[integer++]];
            else if (parts[index] == ArgumentClass::Sse) std::memcpy(&words[index], context->vector[vector++], 8);
        }
        R value;
        std::memcpy(&value, words, sizeof(R));
        return value;
    } else if constexpr (kind == ArgumentClass::Memory) {
        R value;
        std::memcpy(&value, reinterpret_cast<const void*>(hidden), sizeof(R));
        return value;
    } else if constexpr (kind == ArgumentClass::Indirect) {
        R* object = reinterpret_cast<R*>(hidden);
        R value(std::move(*object));
        object->~R();
        return value;
    } else {
        return static_cast<R>(PopX87(context));
    }
}

template <typename R>
consteval std::size_t ReturnBytesOf() {
    if constexpr (std::is_void_v<R> || std::is_reference_v<R>) return 0;
    else if constexpr (UsesHiddenResult<R>) return ((sizeof(R) + 15) / 16) * 16;
    else return 0;
}

template <typename R, typename... Args>
R CallGuest(std::uint64_t target, Args... args) {
    GuestContext* context = CurrentContext();
    const std::uint64_t savedRsp = context->gpr[Rsp];
    constexpr std::size_t returnBytes = ReturnBytesOf<R>();
    constexpr std::size_t stackBytes = (0 + ... + StackBytesOf<Args>()) + 16;
    std::uint64_t base = (savedRsp - 256 - returnBytes - stackBytes) & ~std::uint64_t{15};
    const std::uint64_t hidden = base + stackBytes;
    ArgumentWriter writer{context, 0, 0, reinterpret_cast<std::uint8_t*>(base)};
    if constexpr (UsesHiddenResult<R>) writer.PutInteger(hidden);
    (writer.template Put<Args>(args), ...);
    context->gpr[Rax] = writer.sse;
    context->gpr[Rsp] = base - 8;
    Store<std::uint64_t>(base - 8, 0);
    CallGuestFunction(context, target);
    context->gpr[Rsp] = savedRsp;
    if constexpr (!std::is_void_v<R>) return ReadReturn<R>(context, hidden);
}

inline constexpr std::size_t CallbackSlots = 64;

std::mutex& CallbackMutex();

template <typename R, typename... Args>
struct CallbackPool<R(Args...)> {
    using Pointer = R (*)(Args...);

    static inline std::uint64_t targets[CallbackSlots] = {};
    static inline std::size_t used = 0;

    template <std::size_t Slot>
    static R Thunk(Args... args) {
        return CallGuest<R, Args...>(targets[Slot], args...);
    }

    template <std::size_t... Slots>
    static constexpr std::array<Pointer, CallbackSlots> MakeThunks(std::index_sequence<Slots...>) {
        return {&Thunk<Slots>...};
    }

    static constexpr std::array<Pointer, CallbackSlots> thunks = MakeThunks(std::make_index_sequence<CallbackSlots>{});

    static Pointer Get(std::uint64_t target) {
        std::lock_guard lock(CallbackMutex());
        for (std::size_t index = 0; index < used; ++index) {
            if (targets[index] == target) return thunks[index];
        }
        if (used == CallbackSlots) CallbackPoolExhausted(__PRETTY_FUNCTION__);
        targets[used] = target;
        const Pointer thunk = thunks[used++];
        if (const GuestFunction function = FindGuest(target); function != nullptr) RegisterHost(reinterpret_cast<std::uint64_t>(thunk), function);
        return thunk;
    }
};

template <typename T>
T ConvertFunctionPointer(std::uint64_t address) {
    if (address == 0) return nullptr;
    if (FindGuest(address) == nullptr) return reinterpret_cast<T>(address);
    return CallbackPool<std::remove_pointer_t<T>>::Get(address);
}

template <typename T>
T GuestCallable(std::uint64_t address) {
    static_assert(IsFunctionPointer<T>);
    return ConvertFunctionPointer<T>(address);
}

}

#endif
