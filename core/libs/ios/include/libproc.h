#pragma once

#include <sys/proc_info.h>

#ifdef __cplusplus
extern "C" {
#endif

int proc_pidfdinfo(int pid, int fd, int flavor, void* buffer, int bufferSize);

#ifdef __cplusplus
}
#endif
