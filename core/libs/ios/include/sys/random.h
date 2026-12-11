#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int getentropy(void* buffer, size_t size);

#ifdef __cplusplus
}
#endif
