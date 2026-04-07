#ifndef MYVIBEOS_FORMAT_H
#define MYVIBEOS_FORMAT_H

#include <stdarg.h>
#include "types.h"

typedef void (*format_putc_fn)(char ch, void *ctx);

void vformat_to(format_putc_fn putc_fn, void *ctx, const char *fmt, va_list args);

#endif
