#include <stdarg.h>

#include "format.h"
#include "string.h"

size_t strlen(const char *s) {
  size_t len = 0;
  while (s[len] != '\0') {
    ++len;
  }
  return len;
}

int strcmp(const char *lhs, const char *rhs) {
  while (*lhs != '\0' && *lhs == *rhs) {
    ++lhs;
    ++rhs;
  }
  return (unsigned char)*lhs - (unsigned char)*rhs;
}

int strncmp(const char *lhs, const char *rhs, size_t len) {
  size_t i;

  for (i = 0; i < len; ++i) {
    unsigned char a = (unsigned char)lhs[i];
    unsigned char b = (unsigned char)rhs[i];
    if (a != b) {
      return a - b;
    }
    if (a == '\0') {
      return 0;
    }
  }
  return 0;
}

void *memset(void *dst, int value, size_t len) {
  size_t i;
  unsigned char *ptr = (unsigned char *)dst;

  for (i = 0; i < len; ++i) {
    ptr[i] = (unsigned char)value;
  }
  return dst;
}

void *memcpy(void *dst, const void *src, size_t len) {
  size_t i;
  unsigned char *d = (unsigned char *)dst;
  const unsigned char *s = (const unsigned char *)src;

  for (i = 0; i < len; ++i) {
    d[i] = s[i];
  }
  return dst;
}

static void format_put_unsigned(format_putc_fn putc_fn, void *ctx, uint64_t value,
                                unsigned base, int min_width) {
  char buf[32];
  int idx = 0;

  do {
    unsigned digit = (unsigned)(value % base);
    buf[idx++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
    value /= base;
  } while (value != 0);

  while (idx < min_width) {
    buf[idx++] = '0';
  }

  while (idx > 0) {
    putc_fn(buf[--idx], ctx);
  }
}

void vformat_to(format_putc_fn putc_fn, void *ctx, const char *fmt, va_list args) {
  while (*fmt != '\0') {
    if (*fmt != '%') {
      putc_fn(*fmt++, ctx);
      continue;
    }

    ++fmt;

    if (*fmt == '%') {
      putc_fn(*fmt++, ctx);
      continue;
    }

    if (*fmt == 'l' && fmt[1] == 'u') {
      fmt += 2;
      format_put_unsigned(putc_fn, ctx, va_arg(args, uint64_t), 10, 0);
      continue;
    }

    if (*fmt == 'l' && fmt[1] == 'x') {
      fmt += 2;
      format_put_unsigned(putc_fn, ctx, va_arg(args, uint64_t), 16, 0);
      continue;
    }

    if (*fmt == 's') {
      const char *s = va_arg(args, const char *);
      if (s == 0) {
        s = "(null)";
      }
      while (*s != '\0') {
        putc_fn(*s++, ctx);
      }
      ++fmt;
      continue;
    }

    if (*fmt == 'c') {
      putc_fn((char)va_arg(args, int), ctx);
      ++fmt;
      continue;
    }

    putc_fn('%', ctx);
    if (*fmt != '\0') {
      putc_fn(*fmt++, ctx);
    }
  }
}