#include "log.h"
#include "paging.h"
#include "uapp.h"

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

extern const uint8_t _binary_build_user_hello_elf_start[];
extern const uint8_t _binary_build_user_hello_elf_end[];

static int uapp_has_valid_elf(const struct elf64_ehdr *ehdr, uint64_t size) {
  if (size < sizeof(struct elf64_ehdr)) {
    return 0;
  }
  return ehdr->e_ident[0] == 0x7f &&
         ehdr->e_ident[1] == 'E' &&
         ehdr->e_ident[2] == 'L' &&
         ehdr->e_ident[3] == 'F';
}

void uapp_print_info(void) {
  const uint8_t *start = _binary_build_user_hello_elf_start;
  const uint8_t *end = _binary_build_user_hello_elf_end;
  const struct elf64_ehdr *ehdr = (const struct elf64_ehdr *)(const void *)start;
  uint64_t size = (uint64_t)(uintptr_t)(end - start);

  log_printf("embedded user app:\n");
  log_printf("  name=hello\n");
  log_printf("  source=user/apps/hello.c runtime=user/lib/start.S,user/lib/syscall.c,user/lib/printf.c\n");
  log_printf("  embedding: raw ELF bytes are linked into the kernel data area, not loaded from a filesystem\n");
  log_printf("  kernel image location=[0x%lx,0x%lx) size=%lu\n",
             (uint64_t)(uintptr_t)start, (uint64_t)(uintptr_t)end, size);

  if (!uapp_has_valid_elf(ehdr, size)) {
    log_printf("  elf status=invalid or truncated\n");
    return;
  }

  log_printf("  elf: class=%lu data=%lu machine=0x%lx type=0x%lx phnum=%lu shnum=%lu\n",
             (uint64_t)ehdr->e_ident[4], (uint64_t)ehdr->e_ident[5],
             (uint64_t)ehdr->e_machine, (uint64_t)ehdr->e_type,
             (uint64_t)ehdr->e_phnum, (uint64_t)ehdr->e_shnum);
  log_printf("  expected entry=0x%lx future load_base=0x%lx future user_stack_top=0x%lx\n",
             ehdr->e_entry, (uint64_t)PAGING_USER_LOAD_BASE, (uint64_t)PAGING_USER_STACK_TOP);
  log_printf("  stage boundary: this step only embeds and describes the ELF; it does not load or execute it yet\n");
}