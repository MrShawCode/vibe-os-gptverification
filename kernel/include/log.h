#ifndef MYVIBEOS_LOG_H
#define MYVIBEOS_LOG_H

#include <stdarg.h>

#include "types.h"

void log_init(void);
void log_printf(const char *fmt, ...);
void log_vprintf(const char *fmt, va_list args);
void log_write(const char *s);
const char *log_buffer_data(void);
size_t log_buffer_size(void);

#endif