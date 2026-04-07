#ifndef MYVIBEOS_STRING_H
#define MYVIBEOS_STRING_H

#include "types.h"

size_t strlen(const char *s);
int strcmp(const char *lhs, const char *rhs);
void *memset(void *dst, int value, size_t len);

#endif
