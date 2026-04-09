PROJECT := MyVibeOS
BUILD_DIR := build
ELF := $(BUILD_DIR)/$(PROJECT).elf
MAP := $(BUILD_DIR)/$(PROJECT).map
DISK_IMG := $(BUILD_DIR)/disk64.img
USER_BUILD_DIR := $(BUILD_DIR)/user
USER_EMBED_APP := pcdemo
USER_FS_APPS := ush hello pcdemo pingdemo
USER_FS_ELFS := $(addprefix $(USER_BUILD_DIR)/,$(addsuffix .elf,$(USER_FS_APPS)))
USER_EMBED_ELF := $(USER_BUILD_DIR)/$(USER_EMBED_APP).elf
USER_EMBED_OBJ := $(USER_BUILD_DIR)/$(USER_EMBED_APP)_embed.o
USER_COMMON_C_OBJS := $(USER_BUILD_DIR)/common/user/lib/syscall.o $(USER_BUILD_DIR)/common/user/lib/printf.o
USER_COMMON_ASM_OBJS := $(USER_BUILD_DIR)/common/user/lib/start.o
USER_COMMON_OBJS := $(USER_COMMON_C_OBJS) $(USER_COMMON_ASM_OBJS)
USER_APP_OBJS := $(addprefix $(USER_BUILD_DIR)/apps/,$(addsuffix .o,$(USER_FS_APPS)))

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
	kernel/dev/device.c \
	kernel/dev/platform_irq.c \
	kernel/dev/virtio_blk.c \
	kernel/dev/virtio_net.c \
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

OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(C_SRCS)) \
	$(patsubst %.S,$(BUILD_DIR)/%.o,$(ASM_SRCS)) \
	$(USER_EMBED_OBJ)

QEMUFLAGS := -machine virt -m 128M -smp 1 -nographic -bios default \
	-drive file=$(DISK_IMG),if=none,format=raw,id=vd0 \
	-device virtio-blk-device,drive=vd0 \
	-netdev user,id=net0 \
	-device virtio-net-device,netdev=net0 \
	-kernel $(ELF)

.PHONY: all run clean cscope

all: $(ELF) $(DISK_IMG)

$(ELF): $(OBJS) linker.ld $(USER_FS_ELFS) | $(BUILD_DIR)
	$(LD) $(CFLAGS) $(OBJS) $(LDFLAGS) -o $@

$(USER_BUILD_DIR)/%.elf: $(USER_BUILD_DIR)/apps/%.o $(USER_COMMON_OBJS) user/linker.ld | $(USER_BUILD_DIR)
	$(LD) $(USER_CFLAGS) $< $(USER_COMMON_OBJS) $(USER_LDFLAGS) -o $@

$(USER_EMBED_OBJ): $(USER_EMBED_ELF) | $(USER_BUILD_DIR)
	$(OBJCOPY) -I binary -O elf64-littleriscv -B riscv:rv64 \
		--rename-section .data=.data.uapp,alloc,load,data,contents \
		$< $@

$(DISK_IMG): host-tools/make_fat32_layout.py $(USER_FS_ELFS) | $(BUILD_DIR)
	truncate -s 64M $@
	$(PYTHON) host-tools/make_fat32_layout.py $@ $(USER_FS_ELFS)

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/apps/%.o: user/apps/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/common/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/common/%.o: %.S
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
