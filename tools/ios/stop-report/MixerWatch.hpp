#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class MixerWatch {
public:
    static int Install() {
        const auto registerHost = reinterpret_cast<void (*)(uint64_t, GuestFunction)>(Host::Find("_ZN2rx12RegisterHostEyPFvPNS_12GuestContextEE"));
        const auto hostLookup = reinterpret_cast<GuestFunction (*)(uint64_t)>(Host::Find("_ZN2rx10HostLookupEy"));
        if (registerHost == nullptr || hostLookup == nullptr) return 0;
        int watched = 0;
        Host::EachMixerLibrary([&](void* library) {
            for (Function& function : functions) {
                const auto address = reinterpret_cast<uint64_t>(Host::FindIn(library, function.symbol));
                const GuestFunction original = address != 0 ? hostLookup(address) : nullptr;
                if (original == nullptr || original == function.replacement || function.original != nullptr) continue;
                function.original = original;
                registerHost(address, function.replacement);
                ++watched;
            }
        });
        return watched;
    }

private:
    using Line = typename Host::Line;
    using GuestFunction = void (*)(uint64_t*);

    struct Function {
        const char* symbol;
        GuestFunction replacement;
        GuestFunction original;
    };

    static constexpr int Rax = 0;
    static constexpr int Rcx = 1;
    static constexpr int Rdx = 2;
    static constexpr int Rsp = 4;
    static constexpr int Rsi = 6;
    static constexpr int Rdi = 7;
    static constexpr int R8 = 8;
    static constexpr int R9 = 9;
    static constexpr uint64_t SampleWords = 2048;
    static constexpr uint64_t MatrixWords = 160;
    static constexpr uint64_t ParameterWords = 32;
    static constexpr uint64_t MostSources = 64;
    static constexpr uint64_t WrittenSources = 4;
    static constexpr uint64_t QuietWritten = 2;
    static constexpr uint64_t LoudWritten = 24;
    static constexpr uint64_t LoudTogether = 4;
    static constexpr uint64_t Pause = 1500;

    static inline uint64_t pans = 0;
    static inline uint64_t submissions = 0;
    static inline uint64_t reverbs = 0;
    static inline uint64_t loudWritten = 0;
    static inline uint64_t nextSearch = 0;
    static inline int busy = 0;
    static inline uint32_t samples[SampleWords];

    static bool PowerOfTwo(uint64_t value) { return (value & (value - 1)) == 0; }

    static uint64_t Word(uint64_t address) {
        uint64_t value = 0;
        return Host::Copy(address, &value, sizeof(value)) ? value : 0;
    }

    static uint64_t UsedWords(const uint32_t* words, uint64_t count) {
        while (count > 0 && (words[count - 1] & 0x7fffffff) == 0) --count;
        return count;
    }

    static void WriteWords(const char* name, uint64_t source, uint64_t address, uint64_t most) {
        constexpr uint64_t InLine = 32;
        uint32_t words[MatrixWords] = {};
        Line line;
        if (!Host::Copy(address, words, most * 4)) {
            line.Text(name);
            line.Decimal(source);
            line.Text(" unreadable");
            line.Write();
            return;
        }
        const uint64_t used = UsedWords(words, most);
        for (uint64_t at = 0; at < used || at == 0; at += InLine) {
            line.Text(name);
            line.Decimal(source);
            line.Text(" word");
            line.Decimal(at);
            line.Text(":");
            for (uint64_t index = at; index < at + InLine && index < used; ++index) line.Hex(words[index]);
            line.Write();
        }
    }

    static void WritePointers(const char* name, uint64_t list, uint64_t count) {
        Line line;
        line.Text(name);
        if (list == 0) line.Text(" none");
        for (uint64_t index = 0; list != 0 && index < count && index < 12; ++index) line.Hex(Word(list + index * 8));
        line.Write();
    }

    static uint64_t ReadSamples(uint64_t address) {
        constexpr uint64_t PageWords = 128;
        uint64_t used = 0;
        for (uint64_t at = 0; at < SampleWords; at += PageWords) {
            if (!Host::Copy(address + at * 4, samples + at, PageWords * 4)) break;
            if (const uint64_t here = UsedWords(samples + at, PageWords); here != 0) used = at + here;
        }
        return used;
    }

    static void WriteSource(uint64_t index, uint64_t source, uint64_t parameters, uint64_t matrix) {
        const uint64_t used = ReadSamples(source);
        Line line;
        line.Text(" mixer source");
        line.Decimal(index);
        line.Text(" at");
        line.Hex(source);
        line.Text(" last sound word");
        line.Decimal(used);
        line.Text(" words:");
        for (uint64_t word = 0; word < 24; ++word) line.Hex(samples[word]);
        line.Write();
        WriteWords(" mixer parameters", index, parameters, ParameterWords);
        WriteWords(" mixer matrix", index, matrix, MatrixWords);
    }

    static bool Loud(uint64_t source) {
        constexpr uint64_t Words = 256;
        uint32_t words[Words];
        return source != 0 && Host::Copy(source, words, sizeof(words)) && UsedWords(words, Words) != 0;
    }

    static void Describe(const uint64_t* context, uint64_t number) {
        const uint64_t count = context[Rsi] & 0xffffffff;
        const uint64_t sources = context[Rdx];
        const uint64_t channels = context[R9] & 0xffffffff;
        const uint64_t stack = context[Rsp] + 8;
        const uint64_t parameters = Word(stack);
        const uint64_t matrices = Word(stack + 8);
        uint64_t loud[MostSources];
        uint64_t found = 0;
        for (uint64_t index = 0; index < count && index < MostSources; ++index)
            if (Loud(Word(sources + index * 8))) loud[found++] = index;
        const uint64_t written = __atomic_load_n(&loudWritten, __ATOMIC_RELAXED);
        const bool quiet = number <= QuietWritten;
        if (!quiet && found == 0) return;
        if (found != 0) {
            __atomic_store_n(&loudWritten, written + 1, __ATOMIC_RELAXED);
            if ((written + 1) % LoudTogether == 0) __atomic_store_n(&nextSearch, number + Pause, __ATOMIC_RELAXED);
        }
        Line line;
        line.Text(" mixer call");
        line.Decimal(number);
        line.Text(" sources");
        line.Decimal(count);
        line.Text(" with sound");
        line.Decimal(found);
        line.Text(" source mode");
        line.Decimal(context[Rcx] & 0xffffffff);
        line.Text(" output mode");
        line.Decimal(context[R8] & 0xffffffff);
        line.Text(" channels");
        line.Decimal(channels);
        line.Write();
        WritePointers(" mixer inputs", Word(stack + 16), channels);
        WritePointers(" mixer outputs", Word(stack + 24), channels);
        for (uint64_t place = 0; place < WrittenSources && place < (found != 0 ? found : count); ++place) {
            const uint64_t index = found != 0 ? loud[place] : place;
            WriteSource(index, Word(sources + index * 8), Word(parameters + index * 8), Word(matrices + index * 8));
        }
    }

    static void Pan(uint64_t* context) {
        const uint64_t number = __atomic_add_fetch(&pans, 1, __ATOMIC_RELAXED);
        const bool wanted = number <= QuietWritten || (__atomic_load_n(&loudWritten, __ATOMIC_RELAXED) < LoudWritten && number >= __atomic_load_n(&nextSearch, __ATOMIC_RELAXED));
        if (wanted && __atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE) == 0) {
            Describe(context, number);
            __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
        }
        functions[0].original(context);
        const auto result = static_cast<uint32_t>(context[Rax]);
        if (!PowerOfTwo(number) && (result == 0 || number > 64)) return;
        Line line;
        line.Text(" mixer calls");
        line.Decimal(number);
        line.Text(" last result");
        line.Hex(result);
        line.Text(" written with sound");
        line.Decimal(__atomic_load_n(&loudWritten, __ATOMIC_RELAXED));
        line.Write();
    }

    static void Submit(uint64_t* context) {
        const uint64_t number = __atomic_add_fetch(&submissions, 1, __ATOMIC_RELAXED);
        const uint64_t mode = context[Rsi] & 0xffffffff;
        const uint64_t batches = context[Rdx];
        functions[1].original(context);
        if (!PowerOfTwo(number)) return;
        Line line;
        line.Text(" mixer batches");
        line.Decimal(number);
        line.Text(" mode");
        line.Decimal(mode);
        line.Text(" result");
        line.Hex(static_cast<uint32_t>(context[Rax]));
        for (uint64_t index = 0; index < (mode == 0 ? 1 : mode) && index < 4; ++index) {
            const uint64_t batch = Word(batches + index * 8);
            line.Text(" commands at");
            line.Hex(batch != 0 ? Word(batch) : 0);
            line.Text(" bytes");
            line.Decimal(batch != 0 ? Word(batch + 8) : 0);
            line.Text(" of");
            line.Decimal(batch != 0 ? Word(batch + 16) : 0);
        }
        line.Write();
    }

    static void Reverberate(uint64_t* context) {
        const uint64_t number = __atomic_add_fetch(&reverbs, 1, __ATOMIC_RELAXED);
        if (PowerOfTwo(number)) {
            Line line;
            line.Text(" mixer reverb calls");
            line.Decimal(number);
            line.Text(" mode");
            line.Decimal(context[Rsi] & 0xffffffff);
            line.Text(" outputs");
            line.Decimal(context[Rcx] & 0xffffffff);
            line.Write();
            WriteWords(" mixer reverb input", number, context[Rdx], ParameterWords);
        }
        functions[2].original(context);
    }

    static inline Function functions[] = {{"LA4RCNKnFjg", Pan, nullptr}, {"8fe55ktlNVo", Submit, nullptr}, {"u70oWo92SYQ", Reverberate, nullptr}};
};

}
