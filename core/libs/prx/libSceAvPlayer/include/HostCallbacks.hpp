#ifndef CORE_LIBS_PRX_LIBSCEAVPLAYER_INCLUDE_HOSTCALLBACKS_HPP
#define CORE_LIBS_PRX_LIBSCEAVPLAYER_INCLUDE_HOSTCALLBACKS_HPP

#include "SceTypes.hpp"

#include <cstdint>

#if defined(APS5_RX_GUEST)
#include "rx/Bridge.hpp"
#endif

namespace AvPlayer {

template <typename TFunction>
TFunction HostFunction(TFunction entry) {
#if defined(APS5_RX_GUEST)
    return rx::GuestCallable<TFunction>(reinterpret_cast<std::uint64_t>(entry));
#else
    return entry;
#endif
}

inline AvPlayerMemAllocator HostCallbacks(AvPlayerMemAllocator memory) {
    memory.allocate = HostFunction(memory.allocate);
    memory.deallocate = HostFunction(memory.deallocate);
    memory.allocate_texture = HostFunction(memory.allocate_texture);
    memory.deallocate_texture = HostFunction(memory.deallocate_texture);
    return memory;
}

inline AvPlayerFileReplacement HostCallbacks(AvPlayerFileReplacement file) {
    file.open = HostFunction(file.open);
    file.close = HostFunction(file.close);
    file.read_offset = HostFunction(file.read_offset);
    file.size = HostFunction(file.size);
    return file;
}

inline AvPlayerEventReplacement HostCallbacks(AvPlayerEventReplacement event) {
    event.event_callback = HostFunction(event.event_callback);
    return event;
}

}

#endif
