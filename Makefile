PROJECT := MyVibeOS
BUILD_DIR := build
ELF := $(BUILD_DIR)/$(PROJECT).elf
MAP := $(BUILD_DIR)/$(PROJECT).map

CROSS ?= riscv64-linux-gnu-
CC := $(CROSS)gcc
LD := $(CC)
OBJDUMP := $(CROSS)objdump

QEMU ?= qemu-system-riscv64

CFLAGS := -Wall -Wextra -Werror -std=c11 -ffreestanding -fno-builtin -fno-pic \
	-fno-stack-protector -mcmodel=medany -march=rv64imac -mabi=lp64 \
	-nostdlib -nostartfiles -Ikernel/include
LDFLAGS := -nostdlib -nostartfiles -static -Wl,-Map,$(MAP) -T linker.ld

C_SRCS := \
	kernel/main.c \
	kernel/hal/clock.c \
	kernel/hal/console.c \
	kernel/hal/debug.c \
	kernel/hal/error.c \
	kernel/hal/irq.c \
	kernel/hal/log.c \
	kernel/hal/panic.c \
	kernel/hal/sbi.c \
	kernel/hal/trap.c \
	kernel/dev/platform_irq.c \
	kernel/mm/heap.c \
	kernel/mm/page_alloc.c \
	kernel/mm/paging.c \
	kernel/proc/proc.c \
	kernel/shell/shell.c \
	kernel/utils/string.c

ASM_SRCS := \
	kernel/boot/start.S \
	kernel/boot/trap_entry.S

OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SRCS)) \
	$(patsubst %.S,$(BUILD_DIR)/%.o,$(ASM_SRCS))

QEMUFLAGS := -machine virt -m 128M -smp 1 -nographic -bios default -kernel $(ELF)

.PHONY: all run clean cscope

all: $(ELF)

$(ELF): $(OBJS) linker.ld | $(BUILD_DIR)
	$(LD) $(CFLAGS) $(OBJS) $(LDFLAGS) -o $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

run: $(ELF)
	$(QEMU) $(QEMUFLAGS)

cscope:
	@./host-tools/gen_tags.sh

clean:
	rm -rf $(BUILD_DIR) cscope.out cscope.in.out cscope.po.out cscope.files tags