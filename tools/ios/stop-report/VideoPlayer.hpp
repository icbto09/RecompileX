#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class VideoPlayer {
public:
    static int Install() {
        registerHost = reinterpret_cast<void (*)(uint64_t, GuestFunction)>(Host::Find("_ZN2rx12RegisterHostEyPFvPNS_12GuestContextEE"));
        hostLookup = reinterpret_cast<GuestFunction (*)(uint64_t)>(Host::Find("_ZN2rx10HostLookupEy"));
        findGuest = reinterpret_cast<GuestFunction (*)(uint64_t)>(Host::Find("_ZN2rx9FindGuestEy"));
        callbackFor = reinterpret_cast<uint64_t (*)(uint64_t)>(Host::Find("_ZN2rx18IntegerCallbackForEy"));
        if (registerHost == nullptr || hostLookup == nullptr || findGuest == nullptr || callbackFor == nullptr) return 0;
        Host::EachVideoLibrary([](void* library) {
            for (const Watched& watched : List) {
                const auto address = reinterpret_cast<uint64_t>(Host::FindIn(library, watched.symbol));
                const GuestFunction original = address != 0 ? hostLookup(address) : nullptr;
                if (original == nullptr || count == MostCalls) continue;
                calls[count] = {original, &watched, 0, false};
                registerHost(address, Entry(count));
                ++count;
            }
        });
        return count;
    }

private:
    using Line = typename Host::Line;
    using GuestFunction = void (*)(uint64_t*);

    struct Watched {
        const char* symbol;
        const char* name;
        bool setup;
        bool path;
        bool repeats;
    };
    struct Call {
        GuestFunction original;
        const Watched* watched;
        int made;
        bool succeeded;
    };

    static constexpr int MostCalls = 24;
    static constexpr int Rax = 0;
    static constexpr int Rsi = 6;
    static constexpr int Rdi = 7;
    static constexpr uint64_t CallbackOffsets[] = {0x10, 0x18, 0x20, 0x28, 0x38, 0x40, 0x48, 0x50, 0x60};
    static constexpr Watched List[] = {{"o9eWRkSL+M4", "InitEx", true, false, false}, {"HD1YKVU26-M", "PostInit", false, false, false}, {"KMcEa+rHsIo", "AddSource", false, true, false},
        {"hdTyRzCXQeQ", "StreamCount", false, false, true}, {"ODJK2sn9w4A", "EnableStream", false, false, false}, {"ET4Gr-Uu07s", "Start", false, false, false},
        {"JdksQu8pNdQ", "GetVideoDataEx", false, false, true}, {"Wnp1OVcrZgk", "GetAudioData", false, false, true}, {"ZC17w3vB5Lo", "Stop", false, false, false}, {"NkJwDzKmIlw", "Close", false, false, false}};

    static inline void (*registerHost)(uint64_t, GuestFunction) = nullptr;
    static inline GuestFunction (*hostLookup)(uint64_t) = nullptr;
    static inline GuestFunction (*findGuest)(uint64_t) = nullptr;
    static inline uint64_t (*callbackFor)(uint64_t) = nullptr;
    static inline Call calls[MostCalls] = {};
    static inline int count = 0;

    template <int Index>
    static void Enter(uint64_t* context) { Handle(calls[Index], context); }

    template <int Index = 0>
    static GuestFunction Entry(int index) {
        if constexpr (Index == MostCalls) return nullptr;
        else return index == Index ? Enter<Index> : Entry<Index + 1>(index);
    }

    static void WritePath(Line& line, uint64_t address) {
        char letter[2] = {};
        line.Text(" ");
        for (uint64_t index = 0; index < 200; ++index) {
            uint64_t word = 0;
            if (!Host::Read(address + index / 8 * 8, word)) return;
            letter[0] = static_cast<char>(word >> index % 8 * 8 & 255);
            if (letter[0] == 0) return;
            line.Text(letter);
        }
    }

    static int ConvertCallbacks(uint64_t source, uint64_t* copy, uint64_t words) {
        for (uint64_t index = 0; index < words; ++index)
            if (!Host::Read(source + index * 8, copy[index])) return -1;
        int converted = 0;
        for (const uint64_t offset : CallbackOffsets) {
            uint64_t& callback = copy[offset / 8];
            if (callback == 0 || findGuest(callback) == nullptr) continue;
            callback = callbackFor(callback);
            ++converted;
        }
        return converted;
    }

    static void Handle(Call& call, uint64_t* context) {
        constexpr uint64_t LeastBytes = 0x68;
        constexpr uint64_t MostWords = 0x230 / 8;
        constexpr int MostLines = 3;
        const Watched& watched = *call.watched;
        const uint64_t first = context[Rdi];
        const bool written = __atomic_fetch_add(&call.made, 1, __ATOMIC_RELAXED) < MostLines;
        Line line;
        if (written) {
            line.Text(" video ");
            line.Text(watched.name);
            line.Hex(first);
            if (watched.path) WritePath(line, context[Rsi]);
            line.Write();
        }
        uint64_t copy[MostWords] = {};
        if (uint64_t bytes = 0; watched.setup && first != 0 && Host::Read(first, bytes) && bytes >= LeastBytes) {
            const int converted = ConvertCallbacks(first, copy, bytes / 8 < MostWords ? bytes / 8 : MostWords);
            line.Text(converted >= 0 ? " video callbacks converted" : " video settings unreadable");
            if (converted >= 0) {
                line.Decimal(static_cast<uint64_t>(converted));
                context[Rdi] = reinterpret_cast<uint64_t>(copy);
            }
            line.Write();
        }
        call.original(context);
        const auto result = static_cast<uint32_t>(context[Rax]);
        const bool success = watched.repeats && (result & 255) != 0 && !__atomic_exchange_n(&call.succeeded, true, __ATOMIC_RELAXED);
        if (!written && !success) return;
        line.Text(" video ");
        line.Text(watched.name);
        line.Text(" returned");
        line.Hex(result);
        line.Write();
    }
};

}
