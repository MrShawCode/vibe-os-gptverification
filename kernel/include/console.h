#ifndef MYVIBEOS_CONSOLE_H
#define MYVIBEOS_CONSOLE_H

void console_init(void);
void console_putc(char ch);
void console_write(const char *s);
int console_getc(void);

#endif
