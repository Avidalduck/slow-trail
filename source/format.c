#include "format.h"
#include <math.h>
#include <stdint.h>
#include <stdarg.h>
/* Bounded formatting for game labels and file names. Return the required
 * length even when truncated so a short path buffer can never alias a save.
 * Supported: s, c, %, d, u, lu, lx, zero padding and fixed 0..2 decimals. */
int trail_format(char *dst, size_t capacity, const char *format, ...) {
    va_list args;
    va_start(args, format);
    size_t used = 0;
#define PUT(c)                                                                                          \
    do {                                                                                                \
        char byte = (c);                                                                                \
        if (used + 1 < capacity) dst[used] = byte;                                                      \
        ++used;                                                                                         \
    } while (0)
    while (*format) {
        char ch = *format++;
        if (ch != '%') {
            PUT(ch);
            continue;
        }
        if (*format == 's') {
            ++format;
            const char *p = va_arg(args, const char *);
            while (*p)
                PUT(*p++);
            continue;
        }
        if (*format == '%' || *format == 'c') {
            PUT(*format++ == '%' ? '%' : va_arg(args, int));
            continue;
        }
        int plus = *format == '+';
        format += plus;
        int width = 0, precision = 0;
        if (*format == '0' && format[1] >= '1' && format[1] <= '9') {
            width = format[1] - '0';
            format += 2;
        }
        if (*format == '.' && format[1] >= '0' && format[1] <= '2') {
            precision = format[1] - '0';
            format += 2;
        }
        int wide = *format == 'l';
        format += wide;
        unsigned base = *format == 'x' ? 16 : 10;
        uint64_t value;
        if (*format == 'f') {
            double v = va_arg(args, double);
            if (signbit(v))
                PUT('-');
            else if (plus)
                PUT('+');
            v = fabs(v) * (precision == 2 ? 100 : precision ? 10 : 1);
            if (!(v < 1.e18)) {
                PUT('?');
                ++format;
                continue;
            }
            value = (uint64_t)v;
            double tail = v - (double)value;
            value += tail > .5 || (tail == .5 && (value & 1u));
        } else if (*format == 'd' && !wide) {
            int v = va_arg(args, int);
            if (v < 0) PUT('-');
            value = v < 0 ? 0u - (unsigned)v : (unsigned)v;
        } else if (*format == 'u' || *format == 'x') {
            value = wide ? va_arg(args, unsigned long) : va_arg(args, unsigned);
        } else {
            va_end(args);
            if (capacity) dst[0] = 0;
            return -1;
        }
        ++format;
        char digits[24];
        int n = 0;
        do {
            digits[n++] = "0123456789abcdef"[value % base];
            value /= base;
        } while (value || n <= precision || n < width);
        while (n) {
            if (n == precision) PUT('.');
            PUT(digits[--n]);
        }
    }
#undef PUT
    if (capacity) dst[used < capacity ? used : capacity - 1] = 0;
    va_end(args);
    return (int)used;
}
