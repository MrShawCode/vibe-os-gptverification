#include <stdarg.h>

#include "console.h"
#include "format.h"
#include "log.h"

#define LOG_BUFFER_CAPACITY 4096

static char g_log_buffer[LOG_BUFFER_CAPACITY];
static size_t g_log_length;

static void log_sink_putc(char ch, void *ctx) {
  (void)ctx;
  console_putc(ch);
  if (g_log_length + 1 < LOG_BUFFER_CAPACITY) {
    g_log_buffer[g_log_length++] = ch;
    g_log_buffer[g_log_length] = '\0';
  }
}

void log_init(void) {
  g_log_length = 0;
  g_log_buffer[0] = '\0';
}

void log_write(const char *s) {
  while (*s != '\0') {
    log_sink_putc(*s++, 0);
  }
}

void log_vprintf(const char *fmt, va_list args) {
  vformat_to(log_sink_putc, 0, fmt, args);
}

void log_printf(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  log_vprintf(fmt, args);
  va_end(args);
}

const char *log_buffer_data(void) {
  return g_log_buffer;
}

size_t log_buffer_size(void) {
  return g_log_length;
}