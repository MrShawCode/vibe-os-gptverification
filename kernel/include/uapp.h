#ifndef MYVIBEOS_UAPP_H
#define MYVIBEOS_UAPP_H

#include "types.h"

#define UAPP_ELF_PT_LOAD 1UL

struct elf64_ehdr {
  unsigned char e_ident[16];
  uint16_t e_type;
  uint16_t e_machine;
  uint32_t e_version;
  uint64_t e_entry;
  uint64_t e_phoff;
  uint64_t e_shoff;
  uint32_t e_flags;
  uint16_t e_ehsize;
  uint16_t e_phentsize;
  uint16_t e_phnum;
  uint16_t e_shentsize;
  uint16_t e_shnum;
  uint16_t e_shstrndx;
};

struct elf64_phdr {
  uint32_t p_type;
  uint32_t p_flags;
  uint64_t p_offset;
  uint64_t p_vaddr;
  uint64_t p_paddr;
  uint64_t p_filesz;
  uint64_t p_memsz;
  uint64_t p_align;
};

struct uapp_blob {
  const uint8_t *start;
  const uint8_t *end;
  const struct elf64_ehdr *ehdr;
  uint64_t size;
};

const struct uapp_blob *uapp_default_blob(void);
const char *uapp_default_name(void);
void uapp_print_info(void);

#endif
