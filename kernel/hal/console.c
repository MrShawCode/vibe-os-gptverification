#include "console.h"
#include "sbi.h"

void console_init(void) {}

void console_putc(char ch) {
  if (ch == '\n') {
    sbi_console_putchar('\r');
  }
  sbi_console_putchar((unsigned char)ch);
}

void console_write(const char *s) {
  while (*s != '\0') {
    console_putc(*s++);
  }
}

int console_getc(void) {
  return sbi_console_getchar();
}
