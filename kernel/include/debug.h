#ifndef MYVIBEOS_DEBUG_H
#define MYVIBEOS_DEBUG_H

struct trap_frame;

void debug_dump_trap_frame(const struct trap_frame *frame);
void debug_assert_fail(const char *expr, const char *file, unsigned long line);

#define MYV_ASSERT(expr)                                                   \
  do {                                                                     \
    if (!(expr)) {                                                         \
      debug_assert_fail(#expr, __FILE__, (unsigned long)__LINE__);         \
    }                                                                      \
  } while (0)

#endif