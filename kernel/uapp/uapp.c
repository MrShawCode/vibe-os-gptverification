#include "log.h"
#include "paging.h"
#include "uapp.h"

extern const uint8_t _binary_build_user_yielddemo_elf_start[];
extern const uint8_t _binary_build_user_yielddemo_elf_end[];

static struct uapp_blob g_default_blob;

static int uapp_has_valid_elf(const struct elf64_ehdr *ehdr, uint64_t size) {
  if (size < sizeof(struct elf64_ehdr)) {
    return 0;
  }
  return ehdr->e_ident[0] == 0x7f &&
         ehdr->e_ident[1] == 'E' &&
         ehdr->e_ident[2] == 'L' &&
         ehdr->e_ident[3] == 'F';
}

const struct uapp_blob *uapp_default_blob(void) {
  g_default_blob.start = _binary_build_user_yielddemo_elf_start;
  g_default_blob.end = _binary_build_user_yielddemo_elf_end;
  g_default_blob.ehdr = (const struct elf64_ehdr *)(const void *)g_default_blob.start;
  g_default_blob.size = (uint64_t)(uintptr_t)(g_default_blob.end - g_default_blob.start);
  return &g_default_blob;
}

const char *uapp_default_name(void) {
  return "yielddemo";
}

void uapp_print_info(void) {
  const struct uapp_blob *blob = uapp_default_blob();
  const struct elf64_ehdr *ehdr = blob->ehdr;

  log_printf("embedded user app:\n");
  log_printf("  default name=%s\n", uapp_default_name());
  log_printf("  source=user/apps/yielddemo.c runtime=user/lib/start.S,user/lib/syscall.c,user/lib/printf.c\n");
  log_printf("  embedding: raw ELF bytes are linked into the kernel data area, not loaded from a filesystem\n");
  log_printf("  kernel image location=[0x%lx,0x%lx) size=%lu\n",
             (uint64_t)(uintptr_t)blob->start, (uint64_t)(uintptr_t)blob->end, blob->size);

  if (!uapp_has_valid_elf(ehdr, blob->size)) {
    log_printf("  elf status=invalid or truncated\n");
    return;
  }

  log_printf("  elf: class=%lu data=%lu machine=0x%lx type=0x%lx phnum=%lu shnum=%lu\n",
             (uint64_t)ehdr->e_ident[4], (uint64_t)ehdr->e_ident[5],
             (uint64_t)ehdr->e_machine, (uint64_t)ehdr->e_type,
             (uint64_t)ehdr->e_phnum, (uint64_t)ehdr->e_shnum);
  log_printf("  expected entry=0x%lx future load_base=0x%lx future user_stack_top=0x%lx\n",
             ehdr->e_entry, (uint64_t)PAGING_USER_LOAD_BASE, (uint64_t)PAGING_USER_STACK_TOP);
  log_printf("  loadtest default: stage 5.1 reuses the chapter-4 embedded ELF loader path and now points it at %s\n",
             uapp_default_name());
}
