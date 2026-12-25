#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stop_report {

template <typename Host>
class DriverCalls {
public:
    static void* Wrap(const char* name, void* found) {
        if (found == nullptr || name == nullptr) return found;
        if (Same(name, "vkGetDeviceProcAddr")) return Keep(deviceLookup, found, reinterpret_cast<void*>(DeviceLookup));
        return found;
    }

    static void Report(uint64_t passed) {
        constexpr uint64_t Millisecond = 1000000;
        Line line;
        const uint64_t frames = Taken(shown.count);
        line.Text(" frames");
        line.Decimal(frames);
        line.Text(" over ms");
        line.Decimal(passed / Millisecond);
        if (frames != 0) {
            line.Text(" each ms");
            line.Decimal(passed / Millisecond / frames);
        }
        line.Text(" sent to the GPU");
        line.Decimal(Taken(sent.count));
        line.Text(" taking ms");
        line.Decimal(Taken(sent.nanoseconds) / Millisecond);
        line.Text(" shown taking ms");
        line.Decimal(Taken(shown.nanoseconds) / Millisecond);
        line.Text(" next picture taking ms");
        line.Decimal(Taken(acquired.nanoseconds) / Millisecond);
        line.Write();
        const int count = __atomic_load_n(&waiterCount, __ATOMIC_ACQUIRE);
        for (int index = 0; index < count && index < MostWaiters; ++index) {
            Waiter& waiter = waiters[index];
            const uint64_t waits = Taken(waiter.calls.count);
            const uint64_t nanoseconds = Taken(waiter.calls.nanoseconds);
            if (waits == 0) continue;
            line.Text("   thread \"");
            line.Text(waiter.name);
            line.Text("\" waited for the GPU times");
            line.Decimal(waits);
            line.Text(" taking ms");
            line.Decimal(nanoseconds / Millisecond);
            line.Write();
        }
    }

private:
    using Line = typename Host::Line;
    using Find = void* (*)(void*, const char*);

    struct Calls {
        uint64_t count;
        uint64_t nanoseconds;
    };
    struct Waiter {
        uint64_t thread;
        char name[64];
        Calls calls;
    };

    static constexpr int MostWaiters = 48;

    static inline void* deviceLookup = nullptr;
    static inline void* submit = nullptr;
    static inline void* present = nullptr;
    static inline void* acquire = nullptr;
    static inline void* waitSemaphores = nullptr;
    static inline void* waitFences = nullptr;
    static inline Calls sent = {};
    static inline Calls shown = {};
    static inline Calls acquired = {};
    static inline Waiter waiters[MostWaiters] = {};
    static inline int waiterCount = 0;

    static bool Same(const char* left, const char* right) {
        while (*left != 0 && *left == *right) ++left, ++right;
        return *left == *right;
    }

    static uint64_t Taken(uint64_t& value) { return __atomic_exchange_n(&value, 0, __ATOMIC_RELAXED); }

    static void* Keep(void*& original, void* found, void* replacement) {
        __atomic_store_n(&original, found, __ATOMIC_RELEASE);
        return replacement;
    }

    template <typename Function>
    static Function Original(void* const& original) {
        return reinterpret_cast<Function>(__atomic_load_n(&original, __ATOMIC_ACQUIRE));
    }

    static void Count(Calls& calls, uint64_t began) {
        __atomic_fetch_add(&calls.count, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&calls.nanoseconds, Host::Now() - began, __ATOMIC_RELAXED);
    }

    static Waiter* Current() {
        const uint64_t self = Host::Thread();
        const int count = __atomic_load_n(&waiterCount, __ATOMIC_ACQUIRE);
        for (int index = 0; index < count && index < MostWaiters; ++index)
            if (__atomic_load_n(&waiters[index].thread, __ATOMIC_ACQUIRE) == self) {
                if (waiters[index].name[0] == 0) Host::Name(waiters[index].name, sizeof(waiters[index].name));
                return &waiters[index];
            }
        const int index = __atomic_fetch_add(&waiterCount, 1, __ATOMIC_ACQ_REL);
        if (index >= MostWaiters) return nullptr;
        Host::Name(waiters[index].name, sizeof(waiters[index].name));
        __atomic_store_n(&waiters[index].thread, self, __ATOMIC_RELEASE);
        return &waiters[index];
    }

    static void* DeviceLookup(void* device, const char* name) {
        void* const found = Original<Find>(deviceLookup)(device, name);
        if (found == nullptr || name == nullptr) return found;
        if (Same(name, "vkQueueSubmit")) return Keep(submit, found, reinterpret_cast<void*>(Submit));
        if (Same(name, "vkQueuePresentKHR")) return Keep(present, found, reinterpret_cast<void*>(Present));
        if (Same(name, "vkAcquireNextImageKHR")) return Keep(acquire, found, reinterpret_cast<void*>(Acquire));
        if (Same(name, "vkWaitSemaphoresKHR")) return Keep(waitSemaphores, found, reinterpret_cast<void*>(WaitSemaphores));
        if (Same(name, "vkWaitForFences")) return Keep(waitFences, found, reinterpret_cast<void*>(WaitFences));
        return found;
    }

    static int Submit(void* queue, uint32_t count, const void* submissions, void* fence) {
        const uint64_t began = Host::Now();
        const int result = Original<int (*)(void*, uint32_t, const void*, void*)>(submit)(queue, count, submissions, fence);
        Count(sent, began);
        return result;
    }

    static int Present(void* queue, const void* information) {
        const uint64_t began = Host::Now();
        const int result = Original<int (*)(void*, const void*)>(present)(queue, information);
        Count(shown, began);
        return result;
    }

    static int Acquire(void* device, void* chain, uint64_t limit, void* semaphore, void* fence, uint32_t* index) {
        const uint64_t began = Host::Now();
        const int result = Original<int (*)(void*, void*, uint64_t, void*, void*, uint32_t*)>(acquire)(device, chain, limit, semaphore, fence, index);
        Count(acquired, began);
        return result;
    }

    static int WaitSemaphores(void* device, const void* information, uint64_t limit) {
        const uint64_t began = Host::Now();
        const int result = Original<int (*)(void*, const void*, uint64_t)>(waitSemaphores)(device, information, limit);
        if (Waiter* const waiter = Current()) Count(waiter->calls, began);
        return result;
    }

    static int WaitFences(void* device, uint32_t count, void* const* fences, uint32_t all, uint64_t limit) {
        const uint64_t began = Host::Now();
        const int result = Original<int (*)(void*, uint32_t, void* const*, uint32_t, uint64_t)>(waitFences)(device, count, fences, all, limit);
        if (Waiter* const waiter = Current()) Count(waiter->calls, began);
        return result;
    }
};

}
