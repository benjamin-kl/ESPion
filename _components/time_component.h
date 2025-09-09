#pragma once
#include <sys/time.h>

uint64_t get_time() {
    struct timeval tv;
    gettimeofday(&tv, NULL);

    return tv.tv_sec * 1000000 + tv.tv_usec;
}

void set_time(uint64_t t) {

    struct timeval tv = {
        .tv_sec = static_cast<time_t>(t / 1000000),
        .tv_usec = static_cast<suseconds_t>(t % 1000000)
    };
    settimeofday(&tv, NULL);
}
