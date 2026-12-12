#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTVALIST_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTVALIST_HPP

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

#include <type_traits>

template <typename List>
VaList* GuestVaListFromHost(List& arguments, const char* function) {
#if defined(__x86_64__) || defined(_WIN32)
    static_cast<void>(function);
    if constexpr (std::is_array_v<List>) return reinterpret_cast<VaList*>(&arguments[0]);
    else return reinterpret_cast<VaList*>(arguments);
#else
    static_cast<void>(arguments);
    NotImplemented_nid_no_patch(function);
#endif
}

inline VaList* GuestVaListFromHost(VaList* arguments, const char*) {
    return arguments;
}

inline const VaList* GuestVaListFromHost(const VaList* arguments, const char*) {
    return arguments;
}

#endif
