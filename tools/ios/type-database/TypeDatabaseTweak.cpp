#include "TypeDatabase.hpp"
#include "Trials.hpp"

extern "C" {
void* dlsym(void* handle, const char* name);
void* malloc(size_t size);
void free(void* memory);
int usleep(unsigned int microseconds);
long time(long* result);
int pthread_create(void** thread, const void* attributes, void* (*entry)(void*), void* argument);
long write(int descriptor, const void* bytes, size_t size);
char* getenv(const char* name);
extern unsigned int mach_task_self_;
int vm_read_overwrite(unsigned int task, uintptr_t address, uintptr_t size, uintptr_t data, uintptr_t* copied);
int vm_write(unsigned int task, uintptr_t address, uintptr_t data, unsigned int size);
}

inline void* operator new(size_t, void* place) noexcept {
    return place;
}

#include "Commands.hpp"

namespace {

struct Host {
    static void* Allocate(size_t size) { return malloc(size); }
    static void Release(void* memory) { free(memory); }
    static bool Read(uint64_t address, void* value, size_t size) {
        uintptr_t copied = 0;
        return vm_read_overwrite(mach_task_self_, address, size, reinterpret_cast<uintptr_t>(value), &copied) == 0 && copied == size;
    }
    static bool Store(uint64_t address, const void* value, size_t size) {
        return vm_write(mach_task_self_, address, reinterpret_cast<uintptr_t>(value), static_cast<unsigned int>(size)) == 0;
    }
    static bool Wait(int milliseconds) {
        usleep(static_cast<unsigned int>(milliseconds) * 1000);
        return true;
    }

    static int Function(uint64_t address) {
        using FindGuest = void* (*)(uint64_t);
        static const auto find = reinterpret_cast<FindGuest>(dlsym(reinterpret_cast<void*>(intptr_t{-2}), "_ZN2rx9FindGuestEy"));
        return find == nullptr ? -1 : find(address) != nullptr;
    }

    class Out {
    public:
        Out() { Text("type-database: "); }

        Out& Text(const char* value) {
            while (*value != 0 && size_ < sizeof(text_) - 1) text_[size_++] = *value++;
            return *this;
        }

        Out& Hex(uint64_t value) {
            Text(" 0x");
            return Digits(value, 16);
        }

        Out& Decimal(uint64_t value) {
            Text(" ");
            return Digits(value, 10);
        }

        Out& Bytes(const uint8_t* bytes, uint32_t count) {
            for (uint32_t index = 0; index < count && size_ + 2 < sizeof(text_); ++index) {
                text_[size_++] = "0123456789abcdef"[bytes[index] >> 4];
                text_[size_++] = "0123456789abcdef"[bytes[index] & 15];
            }
            return *this;
        }

        void Write() {
            text_[size_++] = '\n';
            size_t done = 0;
            while (done < size_) {
                const long count = write(2, text_ + done, size_ - done);
                if (count <= 0) break;
                done += static_cast<size_t>(count);
            }
            size_ = 0;
            Text("type-database: ");
            if (++written_ % 200 == 0) usleep(20000);
        }

        static uint32_t Written() { return written_; }

    private:
        Out& Digits(uint64_t value, unsigned base) {
            char digits[24];
            int count = 0;
            do {
                digits[count++] = "0123456789abcdef"[value % base];
                value /= base;
            } while (value != 0);
            while (count > 0 && size_ < sizeof(text_) - 1) text_[size_++] = digits[--count];
            return *this;
        }

        static inline uint32_t written_ = 0;
        char text_[1600];
        size_t size_ = 0;
    };
};

const uint64_t* Value(const char* name) {
    return static_cast<const uint64_t*>(dlsym(reinterpret_cast<void*>(intptr_t{-2}), name));
}

void* Look(void*) {
    constexpr unsigned Poll = 50000;
    constexpr long Settle = 30;
    Host::Out line;
    line.Text("version 9, waiting for the game").Write();
    while (Value("rx_module_base") == nullptr || *Value("rx_module_base") == 0) usleep(Poll);
    const long loaded = time(nullptr);
    const auto waitUntil = [loaded](long seconds) {
        while (time(nullptr) - loaded < seconds) usleep(Poll);
    };
    waitUntil(Settle);
    const auto* low = Value("rx_guest_image_low");
    const auto* size = Value("rx_guest_image_size");
    if (low == nullptr || size == nullptr || *size == 0) {
        line.Text("the game's image is not exported").Write();
        return nullptr;
    }
    constexpr uint64_t Largest = uint64_t{1} << 31;
    const type_database::Image image{reinterpret_cast<const uint8_t*>(*Value("rx_module_base")), *low, *low + (*size < Largest ? *size : Largest)};
    if (const char* commands = getenv("RX_LOOK"); commands != nullptr && *commands != 0) {
        line.Text("commands: ").Text(commands).Write();
        static type_database::Commands<Host> runner(image);
        runner.Run(commands);
        line.Text("commands done").Write();
        return nullptr;
    }
    auto* const memory = Host::Allocate(sizeof(type_database::Reader<Host>));
    if (memory == nullptr) return nullptr;
    line.Text("reading").Write();
    constexpr long First = 300;
    constexpr long Trial = 50;
    constexpr long Pause = 10;
    constexpr float Third = 1.0f / 3.0f;
    constexpr float Quarter = 0.25f;
    static constexpr const char* None[] = {nullptr};
    static constexpr const char* Wanted[] = {type_database::Trials<Host>::Output, type_database::Trials<Host>::RayTrace, nullptr};
    auto* const reader = new (memory) type_database::Reader<Host>(image, None, None);
    if (!reader->Prepare()) return nullptr;
    type_database::Trials<Host> trials(image, *reader);
    trials.Show();
    const char* const wantedScale = getenv("RX_RENDER_SCALE");
    const char* const wantedEffects = getenv("RX_RENDER_EFFECTS");
    const float scale = type_database::Trials<Host>::Scale(wantedScale);
    const bool fewerEffects = wantedEffects != nullptr && wantedEffects[0] == '0' && wantedEffects[1] == 0;
    if (wantedScale != nullptr && scale == 0) line.Text("RX_RENDER_SCALE is not a number from 0.2 to 1").Write();
    if (scale != 0 || fewerEffects) {
        constexpr long TitleScreen = 240;
        const long start = type_database::Trials<Host>::Seconds(getenv("RX_RENDER_AFTER"), TitleScreen);
        line.Text("the settings apply after seconds").Decimal(static_cast<uint64_t>(start)).Write();
        waitUntil(start);
        trials.Hold(scale, fewerEffects);
        return nullptr;
    }
    if (const char* const wanted = getenv("RX_RENDER_TRIALS"); wanted == nullptr || wanted[0] != '1') {
        line.Text("nothing to change").Write();
        return nullptr;
    }
    long next = First;
    const auto until = [&next, loaded] { return time(nullptr) - loaded >= next; };
    waitUntil(next);
    trials.Show();
    trials.FindUpscaler();
    type_database::Objects<Host> objects(*reader, Wanted);
    trials.Meet(objects);
    next += Trial;
    trials.Smaller(Third, false, until);
    next += Pause;
    waitUntil(next);
    next += Trial;
    trials.Smaller(Quarter, false, until);
    next += Pause;
    waitUntil(next);
    next += Trial;
    trials.Smaller(Quarter, true, until);
    trials.Show();
    line.Text("finished").Write();
    return nullptr;
}

struct Install {
    Install() {
        void* thread = nullptr;
        pthread_create(&thread, nullptr, Look, nullptr);
    }
} install;

}
