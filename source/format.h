#pragma once
#include <stddef.h>
/* The SD paths and 3DS overlays use a small, fixed format vocabulary.
 * Keep compile-time argument checking. The host tests can compare against
 * their C library without replacing a symbol in libctru or newlib. */
int trail_format(char *dst, size_t capacity, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
#ifdef __3DS__
#include <stdio.h>
#define snprintf trail_format
#endif
