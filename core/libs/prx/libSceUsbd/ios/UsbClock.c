#include <time.h>

void usbi_get_monotonic_time(struct timespec* time) {
    clock_gettime(CLOCK_MONOTONIC, time);
}

void usbi_get_real_time(struct timespec* time) {
    clock_gettime(CLOCK_REALTIME, time);
}
