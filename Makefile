PROJECT := MyVibeOS
BUILD_DIR := build
ELF := $(BUILD_DIR)/$(PROJECT).elf
MAP := $(BUILD_DIR)/$(PROJECT).map
DISK_IMG := $(BUILD_DIR)/disk64.img
USER_BUILD_DIR := $(BUILD_DIR)/user
USER_APP := pcdemo
USER_ELF := $(USER_BUILD_DIR)/$(USER_APP).elf
USER_EMBED_OBJ := $(USER_BUILD_DIR)/$(USER_APP)_embed.o

CROSS ?= riscv64-linux-gnu-
CC := $(CROSS)gcc
LD := $(CC)
OBJDUMP := $(CROSS)objdump
OBJCOPY := $(CROSS)objcopy
PYTHON ?= python3

QEMU ?= qemu-system-riscv64

CFLAGS := -Wall -Wextra -Werror -std=c11 -ffreestanding -fno-builtin -fno-pic \
	-fno-stack-protector -mcmodel=medany -march=rv64imac -mabi=lp64 \
	-nostdlib -nostartfiles -Ikernel/include
LDFLAGS := -nostdlib -nostartfiles -static -Wl,-Map,$(MAP) -T linker.ld
USER_CFLAGS := -Wall -Wextra -Werror -std=c11 -ffreestanding -fno-builtin -fno-pic \
	-fno-stack-protector -mcmodel=medany -march=rv64imac -mabi=lp64 \
	-nostdlib -nostartfiles -Iuser/lib
USER_LDFLAGS := -nostdlib -nostartfiles -static -Wl,--build-id=none -T user/linker.ld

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
	kernel/dev/virtio_blk.c \
	kernel/fs/fat32.c \
	kernel/fs/vfs.c \
	kernel/mm/heap.c \
	kernel/mm/page_alloc.c \
	kernel/mm/paging.c \
	kernel/proc/proc.c \
	kernel/shell/shell.c \
	kernel/uapp/uapp.c \
	kernel/utils/string.c

ASM_SRCS := \
	kernel/boot/start.S \
	kernel/boot/trap_entry.S \
	kernel/proc/user_enter.S

USER_C_SRCS := \
	user/apps/$(USER_APP).c \
	user/lib/syscall.c \
	user/lib/printf.c

USER_ASM_SRCS := \
	user/lib/start.S

OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SRCS)) \
	$(patsubst %.S,$(BUILD_DIR)/%.o,$(ASM_SRCS)) \
	$(USER_EMBED_OBJ)
USER_OBJS := $(patsubst %.c,$(USER_BUILD_DIR)/%.o,$(USER_C_SRCS)) \
	$(patsubst %.S,$(USER_BUILD_DIR)/%.o,$(USER_ASM_SRCS))

QEMUFLAGS := -machine virt -m 128M -smp 1 -nographic -bios default \
	-drive file=$(DISK_IMG),if=none,format=raw,id=vd0 \
	-device virtio-blk-device,drive=vd0 \
	-kernel $(ELF)

.PHONY: all run clean cscope

all: $(ELF) $(DISK_IMG)

$(ELF): $(OBJS) linker.ld $(USER_ELF) | $(BUILD_DIR)
	$(LD) $(CFLAGS) $(filter-out $(USER_ELF),$(OBJS)) $(LDFLAGS) -o $@

$(USER_ELF): $(USER_OBJS) user/linker.ld | $(USER_BUILD_DIR)
	$(LD) $(USER_CFLAGS) $(USER_OBJS) $(USER_LDFLAGS) -o $@

$(USER_EMBED_OBJ): $(USER_ELF) | $(USER_BUILD_DIR)
	$(OBJCOPY) -I binary -O elf64-littleriscv -B riscv:rv64 \
		--rename-section .data=.data.uapp,alloc,load,data,contents \
		$< $@

$(DISK_IMG): host-tools/make_fat32_layout.py | $(BUILD_DIR)
	truncate -s 64M $@
	$(PYTHON) host-tools/make_fat32_layout.py $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(USER_BUILD_DIR):
	@mkdir -p $(USER_BUILD_DIR)

run: $(ELF) $(DISK_IMG)
	$(QEMU) $(QEMUFLAGS)

cscope:
	@./host-tools/gen_tags.sh

clean:
	rm -rf $(BUILD_DIR) cscope.out cscope.in.out cscope.po.out cscope.files tags
