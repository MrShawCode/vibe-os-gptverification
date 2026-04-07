#ifndef MYVIBEOS_BOOT_H
#define MYVIBEOS_BOOT_H

#include "types.h"

void kernel_main(uint64_t hartid, uint64_t fdt_addr);

#endif
