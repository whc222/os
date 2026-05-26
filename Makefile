K=kernel
U=user

# Common kernel sources (exclude architecture-specific directories and files with arch-specific versions)
# Also exclude stale duplicate files from HAL migration
K_SRC_COMMON := $(filter-out $(wildcard $K/*/rv/*.c) $(wildcard $K/*/la/*.c) $(wildcard $K/*/*/rv/*.c) $(wildcard $K/*/*/la/*.c) $K/trap/trap.c $K/drive/uart.c $K/fs/vfs/vfs_wrap.c, $(wildcard $K/*/*.c) $(wildcard $K/*/*/*.c) $(wildcard $K/*/*/*/*.c))
K_ASM_COMMON := $(filter-out $(wildcard $K/*/rv/*.S) $(wildcard $K/*/la/*.S) $(wildcard $K/*/*/rv/*.S) $(wildcard $K/*/*/la/*.S), $(wildcard $K/*/*.S) $(wildcard $K/*/*/*.S) $(wildcard $K/*/*/*/*.S))

# RISC-V specific sources (exclude stale duplicate files from HAL migration)
K_SRC_RV := $(filter-out $K/drive/rv/virtio_disk.c $K/drive/rv/plic.c, $(wildcard $K/*/rv/*.c) $(wildcard $K/*/*/rv/*.c))
K_ASM_RV := $(wildcard $K/*/rv/*.S) $(wildcard $K/*/*/rv/*.S)

# LoongArch specific sources  
K_SRC_LA := $(wildcard $K/*/la/*.c) $(wildcard $K/*/*/la/*.c)
K_ASM_LA := $(wildcard $K/*/la/*.S) $(wildcard $K/*/*/la/*.S)
# VF2 specific sources
K_SRC_VF2 := $(wildcard $K/*/vf2/*.c) $(wildcard $K/*/*/vf2/*.c)
K_ASM_VF2 := $(wildcard $K/*/vf2/*.S) $(wildcard $K/*/*/vf2/*.S)

# RISC-V specific objects
OBJS_RV = \
  boot/rv/entry.o \
  boot/start-rv.o \
  boot/main-rv.o \
  boot/rv/initcode.o \
  $(K_SRC_COMMON:.c=-rv.o) \
  $(K_ASM_COMMON:.S=-rv.o) \
  $(K_SRC_RV:.c=-rv.o) \
  $(K_ASM_RV:.S=-rv.o)

# LoongArch specific objects  
OBJS_LA = \
  boot/la/entry.o \
  boot/main-la.o \
  boot/la/initcode.o \
  $(K_SRC_COMMON:.c=-la.o) \
  $(K_ASM_COMMON:.S=-la.o) \
  $(K_SRC_LA:.c=-la.o) \
  $(K_ASM_LA:.S=-la.o)

# VF2 specific objects (use init-rv as the first user program, same as qemu)
OBJS_VF2 = \
  boot/vf2/entry.o \
  boot/vf2/main-vf2.o \
  boot/rv/initcode.o \
  $(K_SRC_COMMON:.c=-vf2.o) \
  $(K_ASM_COMMON:.S=-vf2.o) \
  $(K_SRC_RV:.c=-vf2.o) \
  $(K_ASM_RV:.S=-vf2.o) \
  $(K_SRC_VF2:.c=-vf2.o) \
  $(K_ASM_VF2:.S=-vf2.o)

# RISC-V specific objects for sh variant
OBJS_RV_SH = \
  boot/rv/entry.o \
  boot/start-rv.o \
  boot/main-rv.o \
  boot/rv/initcode-sh.o \
  $(K_SRC_COMMON:.c=-rv.o) \
  $(K_ASM_COMMON:.S=-rv.o) \
  $(K_SRC_RV:.c=-rv.o) \
  $(K_ASM_RV:.S=-rv.o)

# LoongArch specific objects for sh variant  
OBJS_LA_SH = \
  boot/la/entry.o \
  boot/main-la.o \
  boot/la/initcode-sh.o \
  $(K_SRC_COMMON:.c=-la.o) \
  $(K_ASM_COMMON:.S=-la.o) \
  $(K_SRC_LA:.c=-la.o) \
  $(K_ASM_LA:.S=-la.o)

# RISC-V toolchain
TOOLPREFIX_RV = riscv64-linux-gnu-
QEMU_RV = qemu-system-riscv64

CC_RV = $(TOOLPREFIX_RV)gcc
AS_RV = $(TOOLPREFIX_RV)gas
LD_RV = $(TOOLPREFIX_RV)ld
OBJCOPY_RV = $(TOOLPREFIX_RV)objcopy
OBJDUMP_RV = $(TOOLPREFIX_RV)objdump

# LoongArch toolchain
TOOLPREFIX_LA = loongarch64-linux-gnu-
# LA 内核需要 QEMU 10.2.0+（8.x 不支持 LoongArch 内核启动方式）
# 如果系统默认版本低于 10.2.0，请设置环境变量：export QEMU_LA=/path/to/qemu-system-loongarch64
QEMU_LA ?= qemu-system-loongarch64

CC_LA = $(TOOLPREFIX_LA)gcc
AS_LA = $(TOOLPREFIX_LA)gas
LD_LA = $(TOOLPREFIX_LA)ld
OBJCOPY_LA = $(TOOLPREFIX_LA)objcopy
OBJDUMP_LA = $(TOOLPREFIX_LA)objdump

define dump_asm
	$(1) -S $(2) > $(3).tmp
	mv -f $(3).tmp $(3)
endef

define dump_sym
	$(1) -t $(2) | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > $(3).tmp
	mv -f $(3).tmp $(3)
endef

# Common CFLAGS
CFLAGS_COMMON = -Wall -Werror -O -fno-omit-frame-pointer -ggdb -gdwarf-2
CFLAGS_COMMON += -MD
CFLAGS_COMMON += -ffreestanding -fno-common -nostdlib
CFLAGS_COMMON += -fno-builtin-strncpy -fno-builtin-strncmp -fno-builtin-strlen -fno-builtin-memset
CFLAGS_COMMON += -fno-builtin-memmove -fno-builtin-memcmp -fno-builtin-log -fno-builtin-bzero
CFLAGS_COMMON += -fno-builtin-strchr -fno-builtin-exit -fno-builtin-malloc -fno-builtin-putc
CFLAGS_COMMON += -fno-builtin-free
CFLAGS_COMMON += -fno-builtin-memcpy -Wno-main -Wno-unused-variable
CFLAGS_COMMON += -fno-builtin-printf -fno-builtin-fprintf -fno-builtin-vprintf
CFLAGS_COMMON += -I./include -I./include/fs/ext4 
CFLAGS_COMMON += -D QEMU

# RISC-V specific CFLAGS
CFLAGS_RV = $(CFLAGS_COMMON)
CFLAGS_RV += -mcmodel=medany -mno-relax
CFLAGS_RV += -D RISCV

# LoongArch specific CFLAGS  
CFLAGS_LA = $(CFLAGS_COMMON)
CFLAGS_LA += -D LOONGARCH
CFLAGS_LA += -Wno-unused-function

# VF2 specific CFLAGS
CFLAGS_VF2 = $(CFLAGS_COMMON)
CFLAGS_VF2 += -mcmodel=medany -mno-relax
CFLAGS_VF2 += -D VF2 -D RISCV
CFLAGS_VF2 += -I./kernel/include

# Add stack protector flags if available
CFLAGS_RV += $(shell $(CC_RV) -fno-stack-protector -E -x c /dev/null >/dev/null 2>&1 && echo -fno-stack-protector)
CFLAGS_LA += $(shell $(CC_LA) -fno-stack-protector -E -x c /dev/null >/dev/null 2>&1 && echo -fno-stack-protector)
CFLAGS_VF2 += $(shell $(CC_RV) -fno-stack-protector -E -x c /dev/null >/dev/null 2>&1 && echo -fno-stack-protector)

# Disable PIE when possible (for Ubuntu 16.10 toolchain)
ifneq ($(shell $(CC_RV) -dumpspecs 2>/dev/null | grep -e '[^f]no-pie'),)
CFLAGS_RV += -fno-pie -no-pie
endif
ifneq ($(shell $(CC_RV) -dumpspecs 2>/dev/null | grep -e '[^f]nopie'),)
CFLAGS_RV += -fno-pie -nopie
endif

ifneq ($(shell $(CC_LA) -dumpspecs 2>/dev/null | grep -e '[^f]no-pie'),)
CFLAGS_LA += -fno-pie -no-pie
endif
ifneq ($(shell $(CC_LA) -dumpspecs 2>/dev/null | grep -e '[^f]nopie'),)
CFLAGS_LA += -fno-pie -nopie
endif

ifneq ($(shell $(CC_RV) -dumpspecs 2>/dev/null | grep -e '[^f]no-pie'),)
CFLAGS_VF2 += -fno-pie -no-pie
endif
ifneq ($(shell $(CC_RV) -dumpspecs 2>/dev/null | grep -e '[^f]nopie'),)
CFLAGS_VF2 += -fno-pie -nopie
endif

# Additional flags for toolchains
CFLAGS_RV += -static -nostartfiles -fno-pic
CFLAGS_LA += -static -nostartfiles -fno-pic
CFLAGS_LA += -Wno-shift-overflow

CFLAGS_VF2 += -static -nostartfiles -fno-pic

# 2K1000 specific CFLAGS
CFLAGS_LA2K1000 = $(CFLAGS_COMMON)
CFLAGS_LA2K1000 += -D LOONGARCH -D LA2K1000
CFLAGS_LA2K1000 += -static -nostartfiles -fno-pic -G 0
CFLAGS_LA2K1000 += -Wno-shift-overflow
CFLAGS_LA2K1000 += -I./include -I./include/fs/ext4 -I./include/board
LDFLAGS = -z max-page-size=4096
LDFLAGS_RV = $(LDFLAGS) -static -nostdlib
LDFLAGS_LA = $(LDFLAGS) -static -nostdlib

ULIB_C_SOURCES = $U/ulib.c $U/printf.c $U/umalloc.c
ULIB_S_SOURCES_RV = $U/usys-rv.S
ULIB_S_SOURCES_LA = $U/usys-la.S
ULIB_O_FILES_RV = $(patsubst %.c,%-rv.o,$(ULIB_C_SOURCES)) $(patsubst %.S,%.o,$(ULIB_S_SOURCES_RV))
ULIB_O_FILES_LA = $(patsubst %.c,%-la.o,$(ULIB_C_SOURCES)) $(patsubst %.S,%.o,$(ULIB_S_SOURCES_LA))

# RISC-V kernel build
kernel-rv: $U/initcode-rv $(OBJS_RV) $K/rv/kernel.ld
	$(LD_RV) $(LDFLAGS_RV) -T $K/rv/kernel.ld -o kernel-rv $(OBJS_RV) 
	$(call dump_asm,$(OBJDUMP_RV),kernel-rv,kernel-rv.asm)
	$(call dump_sym,$(OBJDUMP_RV),kernel-rv,kernel-rv.sym)

# LoongArch kernel build
kernel-la: $U/initcode-la $(OBJS_LA) $K/la/kernel.ld
	$(LD_LA) $(LDFLAGS_LA) -T $K/la/kernel.ld -o kernel-la $(OBJS_LA) 
	$(call dump_asm,$(OBJDUMP_LA),kernel-la,kernel-la.asm)
	$(call dump_sym,$(OBJDUMP_LA),kernel-la,kernel-la.sym)

# RISC-V kernel build for sh variant
kernel-rv-sh: $U/initcode-rv-sh $(OBJS_RV_SH) $K/rv/kernel.ld
	$(LD_RV) $(LDFLAGS_RV) -T $K/rv/kernel.ld -o kernel-rv-sh $(OBJS_RV_SH) 
	$(call dump_asm,$(OBJDUMP_RV),kernel-rv-sh,kernel-rv-sh.asm)
	$(call dump_sym,$(OBJDUMP_RV),kernel-rv-sh,kernel-rv-sh.sym)

# LoongArch kernel build for sh variant
kernel-la-sh: $U/initcode-la-sh $(OBJS_LA_SH) $K/la/kernel.ld
	$(LD_LA) $(LDFLAGS_LA) -T $K/la/kernel.ld -o kernel-la-sh $(OBJS_LA_SH) 
	$(call dump_asm,$(OBJDUMP_LA),kernel-la-sh,kernel-la-sh.asm)
	$(call dump_sym,$(OBJDUMP_LA),kernel-la-sh,kernel-la-sh.sym)

# === VF2 构建目标 ===

# VF2 main target - builds everything needed for VF2
vf2: kernel-vf2
	@echo "=== VF2 build complete ==="
	@echo "Ready for VF2 deployment!"

# 2K1000 main target - builds everything needed for 2K1000
2k1000: kernel-la2k1000
	@echo "=== 2K1000 build complete ==="
	@echo "Ready for 2K1000 deployment!"



# VF2 ramdisk binary generation (depends on user programs)
ramdisk.img: $(UPROGS_RV) tools/create_ramdisk.sh
	@echo "=== Creating RAMDisk for VF2 ==="
	@$(MAKE) $(UPROGS_RV)
	@./tools/create_ramdisk.sh riscv-vf2

# VF2 kernel with ramdisk (binary embedded); ensure init-rv is built
kernel-vf2: $U/initcode-rv $(OBJS_VF2) $K/vf2/kernel.ld ramdisk.img
	@echo "=== Building VF2 kernel ==="
	# Convert raw image to object with symbols; put section into .rodata.ramdisk and page align
	$(OBJCOPY_RV) -I binary -O elf64-littleriscv -B riscv \
	  --rename-section .data=.ramdisk,alloc,load,readonly,data,contents \
	  --set-section-alignment .ramdisk=4096 \
	  ramdisk.img ramdisk.o
	$(LD_RV) -r -o ramdisk-embed.o ramdisk.o
	$(LD_RV) $(LDFLAGS_RV) -T $K/vf2/kernel.ld -o kernel-vf2 $(OBJS_VF2) ramdisk-embed.o
	$(call dump_asm,$(OBJDUMP_RV),kernel-vf2,kernel-vf2.asm)
	$(call dump_sym,$(OBJDUMP_RV),kernel-vf2,kernel-vf2.sym)
	$(OBJCOPY_RV) -O binary kernel-vf2 kernel-vf2.bin
	@echo "=== VF2 kernel build completed ==="
	@echo "Kernel binary: kernel-vf2.bin"
	@ls -lh kernel-vf2.bin

# RISC-V initcode build
$U/initcode-rv: $U/initcode.S $U/init-rv.c $(ULIB_C_SOURCES) $(ULIB_S_SOURCES_RV)
	@echo "--- Building RISC-V initcode and its dependencies ---"
	# Step 1: Compile all necessary C source files
	$(CC_RV) $(CFLAGS_RV) -c -o $U/initcode-rv.o $U/initcode.S
	$(CC_RV) $(CFLAGS_RV) -c -o $U/init-rv.o $U/init-rv.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/ulib-rv.o $U/ulib.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/printf-rv.o $U/printf.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/umalloc-rv.o $U/umalloc.c
	# Step 2: Generate and compile usys.S
	perl $U/usys-rv.pl > $U/usys-rv.S
	$(CC_RV) $(CFLAGS_RV) -c -o $U/usys-rv.o $U/usys-rv.S
	# Step 3: Link everything together
	@echo "--- Linking RISC-V initcode ---"
	$(LD_RV) $(LDFLAGS_RV) -N -e start -Ttext 0 -o $U/initcode-rv.out $U/initcode-rv.o $U/init-rv.o $(ULIB_O_FILES_RV)
	$(OBJCOPY_RV) -S -O binary $U/initcode-rv.out $@
	$(call dump_asm,$(OBJDUMP_RV),$U/initcode-rv.out,$U/initcode-rv.asm)
	rm -f $U/initcode-rv.out

# LoongArch initcode build
$U/initcode-la: $U/initcode-la.S $U/init-la.c $(ULIB_C_SOURCES) $(ULIB_S_SOURCES_LA)
	@echo "--- Building LoongArch initcode and its dependencies ---"
	# Step 1: Compile all necessary C source files
	$(CC_LA) $(CFLAGS_LA) -c -o $U/initcode-la.o $U/initcode-la.S
	$(CC_LA) $(CFLAGS_LA) -c -o $U/init-la.o $U/init-la.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/ulib-la.o $U/ulib.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/printf-la.o $U/printf.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/umalloc-la.o $U/umalloc.c
	# Step 2: Generate and compile usys.S
	perl $U/usys-la.pl > $U/usys-la.S
	$(CC_LA) $(CFLAGS_LA) -c -o $U/usys-la.o $U/usys-la.S
	# Step 3: Link everything together
	@echo "--- Linking LoongArch initcode ---"
	$(LD_LA) $(LDFLAGS_LA) -N -e start -Ttext 0 -o $U/initcode-la.out $U/initcode-la.o $U/init-la.o $(ULIB_O_FILES_LA)
	$(OBJCOPY_LA) -S -O binary $U/initcode-la.out $@
	$(call dump_asm,$(OBJDUMP_LA),$U/initcode-la.out,$U/initcode-la.asm)
	rm -f $U/initcode-la.out

# RISC-V initcode build for sh variant (using init-sh.c)
$U/initcode-rv-sh: $U/initcode.S $U/init-sh.c $(ULIB_C_SOURCES) $(ULIB_S_SOURCES_RV)
	@echo "--- Building RISC-V initcode-sh and its dependencies ---"
	# Step 1: Compile all necessary C source files
	$(CC_RV) $(CFLAGS_RV) -c -o $U/initcode-rv-sh.o $U/initcode.S
	$(CC_RV) $(CFLAGS_RV) -c -o $U/init-sh-rv.o $U/init-sh.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/ulib-rv.o $U/ulib.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/printf-rv.o $U/printf.c
	$(CC_RV) $(CFLAGS_RV) -c -o $U/umalloc-rv.o $U/umalloc.c
	# Step 2: Generate and compile usys.S (re-using existing usys-rv.S/o)
	# Note: usys-rv.S is already handled by $U/usys-rv.S target
	$(CC_RV) $(CFLAGS_RV) -c -o $U/usys-rv.o $U/usys-rv.S
	# Step 3: Link everything together
	@echo "--- Linking RISC-V initcode-sh ---"
	$(LD_RV) $(LDFLAGS_RV) -N -e start -Ttext 0 -o $U/initcode-rv-sh.out $U/initcode-rv-sh.o $U/init-sh-rv.o $(ULIB_O_FILES_RV)
	$(OBJCOPY_RV) -S -O binary $U/initcode-rv-sh.out $@
	$(call dump_asm,$(OBJDUMP_RV),$U/initcode-rv-sh.out,$U/initcode-rv-sh.asm)
	rm -f $U/initcode-rv-sh.out

# LoongArch initcode build for sh variant (using init-sh.c)
$U/initcode-la-sh: $U/initcode-la.S $U/init-sh.c $(ULIB_C_SOURCES) $(ULIB_S_SOURCES_LA)
	@echo "--- Building LoongArch initcode-sh and its dependencies ---"
	# Step 1: Compile all necessary C source files
	$(CC_LA) $(CFLAGS_LA) -c -o $U/initcode-la-sh.o $U/initcode-la.S
	$(CC_LA) $(CFLAGS_LA) -c -o $U/init-sh-la.o $U/init-sh.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/ulib-la.o $U/ulib.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/printf-la.o $U/printf.c
	$(CC_LA) $(CFLAGS_LA) -c -o $U/umalloc-la.o $U/umalloc.c
	# Step 2: Generate and compile usys.S (re-using existing usys-la.S/o)
	# Note: usys-la.S is already handled by $U/usys-la.S target
	$(CC_LA) $(CFLAGS_LA) -c -o $U/usys-la.o $U/usys-la.S
	# Step 3: Link everything together
	@echo "--- Linking LoongArch initcode-sh ---"
	$(LD_LA) $(LDFLAGS_LA) -N -e start -Ttext 0 -o $U/initcode-la-sh.out $U/initcode-la-sh.o $U/init-sh-la.o $(ULIB_O_FILES_LA)
	$(OBJCOPY_LA) -S -O binary $U/initcode-la-sh.out $@
	$(call dump_asm,$(OBJDUMP_LA),$U/initcode-la-sh.out,$U/initcode-la-sh.asm)
	rm -f $U/initcode-la-sh.out

tags: $(OBJS_RV) $(OBJS_LA) _init
	etags *.S *.c

ULIB_RV = $U/ulib-rv.o $U/usys-rv.o $U/printf-rv.o $U/umalloc-rv.o
ULIB_LA = $U/ulib-la.o $U/usys-la.o $U/printf-la.o $U/umalloc-la.o

$U/_%-rv: $U/%-rv.o $(ULIB_RV)
	$(LD_RV) $(LDFLAGS_RV) -T $U/user.ld -o $@ $^
	$(call dump_asm,$(OBJDUMP_RV),$@,$*-rv.asm)
	$(call dump_sym,$(OBJDUMP_RV),$@,$*-rv.sym)

$U/_%-la: $U/%-la.o $(ULIB_LA)
	$(LD_LA) $(LDFLAGS_LA) -T $U/user-la.ld -o $@ $^
	$(call dump_asm,$(OBJDUMP_LA),$@,$*-la.asm)
	$(call dump_sym,$(OBJDUMP_LA),$@,$*-la.sym)

$U/usys-rv.S : $U/usys-rv.pl
	perl $U/usys-rv.pl > $U/usys-rv.S

$U/usys-rv.o : $U/usys-rv.S
	$(CC_RV) $(CFLAGS_RV) -c -o $U/usys-rv.o $U/usys-rv.S

$U/usys-la.S : $U/usys-la.pl
	perl $U/usys-la.pl > $U/usys-la.S

$U/usys-la.o : $U/usys-la.S
	$(CC_LA) $(CFLAGS_LA) -c -o $U/usys-la.o $U/usys-la.S

$U/_forktest-rv: $U/forktest-rv.o $(ULIB_RV)
	# forktest has less library code linked in - needs to be small
	# in order to be able to max out the proc table.
	$(LD_RV) $(LDFLAGS_RV) -N -e main -Ttext 0 -o $U/_forktest-rv $U/forktest-rv.o $(ULIB_RV)
	$(call dump_asm,$(OBJDUMP_RV),$U/_forktest-rv,$U/forktest-rv.asm)

$U/_forktest-la: $U/forktest-la.o $(ULIB_LA)
	# forktest has less library code linked in - needs to be small
	# in order to be able to max out the proc table.
	$(LD_LA) $(LDFLAGS_LA) -N -e main -Ttext 0 -o $U/_forktest-la $U/forktest-la.o $(ULIB_LA)
	$(call dump_asm,$(OBJDUMP_LA),$U/_forktest-la,$U/forktest-la.asm)

# Prevent deletion of intermediate files, e.g. cat.o, after first build, so
# that disk image changes after first build are persistent until clean.  More
# details:
# http://www.gnu.org/software/make/manual/html_node/Chained-Rules.html
.PRECIOUS: %-rv.o %-la.o

# List of user programs to be included in the filesystem image
UPROGS_RV=\
	$U/_cat-rv\
	$U/_echo-rv\
	$U/_forktest-rv\
	$U/_grep-rv\
	$U/_kill-rv\
	$U/_mkdir-rv\
	$U/_rm-rv\
	$U/_sh-rv\
	$U/_wc-rv\
	$U/_ls-rv\
	$U/_zombie-rv\
	$U/_sigtest-rv\
	$U/_pptest-rv\
	$U/_simple-rv\
	$U/_futex-rv\
	$U/_vfs_test1-rv\
	$U/_vfs_test2-rv\
	$U/_vfs_hello-rv\
	$U/_ln-rv\
	$U/_cp-rv\
	$U/_mv-rv\
	$U/_pwd-rv\
	$U/_rmdir-rv\
	$U/_symlink-rv\
	$U/_readlink-rv\
	$U/_chmod-rv\
	$U/_touch-rv\
	$U/_mknod-rv\
	$U/_stat-rv\
	$U/_mount-rv\
	$U/_umount-rv\

UPROGS_LA=\
	$U/_cat-la\
	$U/_echo-la\
	$U/_forktest-la\
	$U/_grep-la\
	$U/_kill-la\
	$U/_mkdir-la\
	$U/_rm-la\
	$U/_sh-la\
	$U/_wc-la\
	$U/_ls-la\
	$U/_zombie-la\
	$U/_sigtest-la\
	$U/_pptest-la\
	$U/_simple-la\
	$U/_futex-la\
	$U/_vfs_test1-la\
	$U/_vfs_test2-la\
	$U/_vfs_hello-la\
	$U/_ln-la\
	$U/_cp-la\
	$U/_mv-la\
	$U/_pwd-la\
	$U/_rmdir-la\
	$U/_symlink-la\
	$U/_readlink-la\
	$U/_chmod-la\
	$U/_touch-la\
	$U/_mknod-la\
	$U/_stat-la\
	$U/_mount-la\
	$U/_umount-la\
#
# === MODIFIED SECTION: Building the ext4 Filesystem Image ===
#
# This section creates an ext4-formatted disk image `fs-rv-sh.img`
# and copies the user programs into it.
# This requires privileges and standard Linux tools (dd, mkfs.ext4, mount).
#

#
# === MODIFIED SECTION: Building the ext4 Filesystem Image (v2) ===
#
# This version incorporates best-practice parameters from your other Makefile
# to ensure compatibility with the lwext4 library in the kernel.
#

# Define a temporary mount point
MNT_DIR := fs_mnt
DEBUGFS_RV_CMDS := fs-rv-sh.debugfs
DEBUGFS_LA_CMDS := fs-la-sh.debugfs
# Define image size in Megabytes (feel free to adjust)
IMG_SIZE_MB := 256
FAT32_IMG_SIZE_MB := 32

FORCE:

fat32.img: FORCE
	@echo "--- Creating FAT32 test image (fat32.img) ---"
	@dd if=/dev/zero of=fat32.img bs=1M count=$(FAT32_IMG_SIZE_MB)
	@if command -v mkfs.vfat >/dev/null 2>&1; then \
		mkfs.vfat -F 32 -n FATTEST fat32.img; \
	else \
		mkfs.fat -F 32 -n FATTEST fat32.img; \
	fi
	@echo "--- FAT32 test image created successfully ---"

fs-rv.img: fs-rv-sh.img fat32.img

fs-rv-sh.img: FORCE $(UPROGS_RV) README
	@echo "--- Creating filesystem image (fs-rv-sh.img) ---"
	@echo "Creating a $(IMG_SIZE_MB)MB disk image..."
	@dd if=/dev/zero of=fs-rv-sh.img bs=1M count=$(IMG_SIZE_MB)
	@echo "Formatting with ext4 (disabling metadata_csum for lwext4 compatibility)..."
	@mkfs.ext4 -O ^metadata_csum -F -b 4096 -L rootfs fs-rv-sh.img
	@echo "Copying user programs..."
	@printf "write README README\n" > $(DEBUGFS_RV_CMDS)
	@for prog in $(UPROGS_RV); do \
		name=`basename $$prog | sed 's/^_//' | sed 's/-rv$$//'`; \
		printf "write $$prog $$name\n" >> $(DEBUGFS_RV_CMDS); \
	done
	@debugfs -w -f $(DEBUGFS_RV_CMDS) fs-rv-sh.img >/dev/null
	@rm -f $(DEBUGFS_RV_CMDS)
	@for prog in sh mount umount touch mv; do \
		debugfs -R "stat $$prog" fs-rv-sh.img >/dev/null 2>&1 || { \
			echo "ERROR: $$prog missing from fs-rv-sh.img"; \
			exit 1; \
		}; \
	done
	@echo "--- Filesystem image created successfully ---"


fs-la.img: fs-la-sh.img fat32.img

fs-la-sh.img: FORCE $(UPROGS_LA) README
	@echo "--- Creating filesystem image (fs-la-sh.img) ---"
	@echo "Creating a $(IMG_SIZE_MB)MB disk image..."
	@dd if=/dev/zero of=fs-la-sh.img bs=1M count=$(IMG_SIZE_MB)
	@echo "Formatting with ext4 (disabling metadata_csum for lwext4 compatibility)..."
	@mkfs.ext4 -O ^metadata_csum -F -b 4096 -L rootfs fs-la-sh.img
	@echo "Copying user programs..."
	@printf "write README README\n" > $(DEBUGFS_LA_CMDS)
	@for prog in $(UPROGS_LA); do \
		name=`basename $$prog | sed 's/^_//' | sed 's/-la$$//'`; \
		printf "write $$prog $$name\n" >> $(DEBUGFS_LA_CMDS); \
	done
	@debugfs -w -f $(DEBUGFS_LA_CMDS) fs-la-sh.img >/dev/null
	@rm -f $(DEBUGFS_LA_CMDS)
	@for prog in sh mount umount touch mv; do \
		debugfs -R "stat $$prog" fs-la-sh.img >/dev/null 2>&1 || { \
			echo "ERROR: $$prog missing from fs-la-sh.img"; \
			exit 1; \
		}; \
	done
	@echo "--- Filesystem image created successfully ---"

ext2.img: FORCE
	@echo "--- Creating EXT2 test image (ext2.img) ---"
	@dd if=/dev/zero of=ext2.img bs=1M count=64
	@mkfs.ext2 -F -b 4096 ext2.img

fs-la-sh-combined.img: fs-la-sh.img fat32.img xv6fs.img ext2.img tools/mkpart.sh
	@echo "--- Creating combined MBR-partitioned image for LA ---"
	tools/mkpart.sh $@ fs-la-sh.img 0x83 524288 fat32.img 0x0C 65536 xv6fs.img 0x83 4096 ext2.img 0x83 131072
	@echo "--- Combined image created successfully ---"


-include kernel/*.d user/*.d

# RISC-V object file compilation rules
%-rv.o: %.c
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

%-rv.o: %.S
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

boot/main-rv.o: boot/main.c
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

boot/start-rv.o: boot/rv/start.c
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

boot/rv/entry.o: boot/rv/entry.S
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

# LoongArch object file compilation rules  
%-la.o: %.c
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

%-la.o: %.S
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

boot/main-la.o: boot/main.c
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

boot/la/entry.o: boot/la/entry.S
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

boot/rv/initcode.o: boot/rv/initcode.S $U/initcode-rv
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $<

boot/la/initcode.o: boot/la/initcode.S $U/initcode-la
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

# New initcode object files for sh variant
boot/rv/initcode-sh.o: boot/rv/initcode-sh.S $U/initcode-rv-sh
	$(CC_RV) $(CFLAGS_RV) -c -o $@ $< 

boot/la/initcode-sh.o: boot/la/initcode-sh.S $U/initcode-la-sh
	$(CC_LA) $(CFLAGS_LA) -c -o $@ $<

# === VF2 编译规则 ===

# VF2 object file compilation rules
%-vf2.o: %.c
	$(CC_RV) $(CFLAGS_VF2) -c -o $@ $<

%-vf2.o: %.S
	$(CC_RV) $(CFLAGS_VF2) -c -o $@ $<

boot/vf2/entry.o: boot/vf2/entry.S
	$(CC_RV) $(CFLAGS_VF2) -c -o $@ $<

boot/vf2/main-vf2.o: boot/vf2/main.c
	$(CC_RV) $(CFLAGS_VF2) -c -o $@ $<

# Remove old dependency on ramdisk header; binary embedding is used instead

kernel/fs/ramdisk-vf2.o: kernel/fs/ramdisk.c
	$(CC_RV) $(CFLAGS_VF2) -c -o $@ $<

# 2K1000 object file compilation rules
%-la2k1000.o: %.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
%-la2k1000.o: %.S
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

# Also support suffix "-2k1000.o" for explicitly named objects
%-2k1000.o: %.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
%-2k1000.o: %.S
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

boot/2k1000/entry.o: boot/2k1000/entry.S
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

boot/2k1000/main-2k1000.o: boot/2k1000/main-2k1000.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

boot/2k1000/early_uart.o: boot/2k1000/early_uart.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

kernel/fs/ramdisk-2k1000.o: kernel/fs/ramdisk.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

# Ensure iointc-2k1000.o uses LA2K1000 flags
kernel/trap/la/iointc-2k1000.o: kernel/trap/la/iointc-2k1000.c
	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

all: kernel-rv kernel-la

# 2K1000 ramdisk binary generation (depends on user programs)
ramdisk-2k1000.img: $(UPROGS_LA) tools/create_ramdisk.sh
	@echo "=== Creating RAMDisk for 2K1000 ==="
	@$(MAKE) $(UPROGS_LA)
	@./tools/create_ramdisk.sh loongarch-2k1000
	@cp -f ramdisk.img $@

# 2K1000 specific objects
OBJS_LA2K1000 = \
  boot/2k1000/entry.o \
  boot/2k1000/early_uart.o \
  boot/2k1000/main-2k1000.o \
  boot/la/initcode.o \
  $(K_SRC_COMMON:.c=-la2k1000.o) \
  $(K_ASM_COMMON:.S=-la2k1000.o) \
  $(K_SRC_LA:.c=-la2k1000.o) \
  $(K_ASM_LA:.S=-la2k1000.o)

# 2K1000 kernel with ramdisk (binary embedded)
kernel-la2k1000: $U/initcode-la $(OBJS_LA2K1000) $K/2k1000/kernel.ld ramdisk-2k1000.img
	@echo "=== Building 2K1000 kernel ==="
	$(OBJCOPY_LA) -I binary -O elf64-loongarch -B loongarch \
	  --rename-section .data=.ramdisk,alloc,load,readonly,data,contents \
	  --set-section-alignment .ramdisk=4096 \
	  ramdisk.img ramdisk-2k1000.o
	$(LD_LA) -r -o ramdisk-embed-2k1000.o ramdisk-2k1000.o
	$(LD_LA) $(LDFLAGS_LA) -T $K/2k1000/kernel.ld -o kernel-la2k1000 $(OBJS_LA2K1000) ramdisk-embed-2k1000.o
	$(call dump_asm,$(OBJDUMP_LA),kernel-la2k1000,kernel-la2k1000.asm)
	$(call dump_sym,$(OBJDUMP_LA),kernel-la2k1000,kernel-la2k1000.sym)
	$(OBJCOPY_LA) -O binary kernel-la2k1000 kernel-la2k1000.bin
	@echo "=== 2K1000 kernel build completed ==="
	@echo "Kernel binary: kernel-la2k1000.bin"
	@ls -lh kernel-la2k1000.bin

clean: 
	rm -f *.tex *.dvi *.idx *.aux *.log *.ind *.ilg \
	*/*.o */*/*.o */*/*/*.o */*.d */*/*.d */*/*/*.d */*.asm */*.sym \
	*/*-rv.o */*-la.o */*-vf2.o */*-la2k1000.o */*-2k1000.o */*/*-rv.o */*/*-la.o */*/*-vf2.o */*/*-la2k1000.o \
	*/*/*/*-rv.o */*/*/*-la.o */*/*/*-vf2.o */*/*/*-la2k1000.o \
	$U/initcode-rv $U/initcode-la $U/initcode-rv.out $U/initcode-la.out \
	$U/initcode-rv-sh $U/initcode-la-sh $U/initcode-rv-sh.out $U/initcode-la-sh.out \
	 kernel-rv kernel-la kernel-vf2 kernel-la2k1000 \
	kernel-rv.asm kernel-la.asm kernel-vf2.asm kernel-la2k1000.asm \
	kernel-rv.sym kernel-la.sym kernel-vf2.sym kernel-la2k1000.sym \
	kernel-rv-sh kernel-la-sh kernel-rv-sh.asm kernel-la-sh.asm \
	kernel-rv-sh.sym kernel-la-sh.sym \
	 kernel-vf2.bin kernel-la2k1000.bin \
		 fs-rv-sh.img fs-la-sh.img fs-la-sh-combined.img fat32.img xv6fs.img ext2.img mkfs/mkfs .gdbinit \
        $U/usys-rv.S $U/usys-la.S \
	 include/ramdisk_img.h \
	 ramdisk.img ramdisk.o ramdisk-embed.o \
	 ramdisk-2k1000.img ramdisk-2k1000.o ramdisk-embed-2k1000.o \
	$(UPROGS_RV) $(UPROGS_LA)

# try to generate a unique GDB port
GDBPORT = $(shell expr `id -u` % 5000 + 26000)
# QEMU's gdb stub command line changed in 0.11
QEMUGDB_RV = $(shell if $(QEMU_RV) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)
QEMUGDB_LA = $(shell if $(QEMU_LA) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)

ifndef CPUS
CPUS := 1
endif

# RISC-V QEMU options
QEMUOPTS_RV = -machine virt -bios default -kernel kernel-rv -m 1G -smp $(CPUS) -serial stdio -display none
QEMUOPTS_RV += -drive file=sdcard-rv.img,if=none,format=raw,id=x0
QEMUOPTS_RV += -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
QEMUOPTS_RV += -rtc base=utc

# LoongArch QEMU options
QEMUOPTS_LA = -kernel kernel-la -m 1G -serial stdio -display none -smp 1
QEMUOPTS_LA += -drive file=sdcard-la.img,if=none,format=raw,id=x0
QEMUOPTS_LA += -device virtio-blk-pci,drive=x0
QEMUOPTS_LA += -no-reboot -device virtio-net-pci,netdev=net0 -netdev user,id=net0
QEMUOPTS_LA += -rtc base=utc

# RISC-V QEMU options for sh variant (using fs-rv-sh.img)
QEMUOPTS_SH_RV = -machine virt -bios default -kernel kernel-rv-sh -m 1G -smp $(CPUS) -serial stdio -display none
QEMUOPTS_SH_RV += -drive file=fs-rv-sh.img,if=none,format=raw,id=x0
QEMUOPTS_SH_RV += -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
QEMUOPTS_SH_RV += -drive file=fat32.img,if=none,format=raw,id=x1
QEMUOPTS_SH_RV += -device virtio-blk-device,drive=x1,bus=virtio-mmio-bus.1
QEMUOPTS_SH_RV += -drive file=xv6fs.img,if=none,format=raw,id=x2
QEMUOPTS_SH_RV += -device virtio-blk-device,drive=x2,bus=virtio-mmio-bus.2
QEMUOPTS_SH_RV += -drive file=ext2.img,if=none,format=raw,id=x3
QEMUOPTS_SH_RV += -device virtio-blk-device,drive=x3,bus=virtio-mmio-bus.3
QEMUOPTS_SH_RV += -rtc base=utc

# LoongArch QEMU options for sh variant (using fs-la-sh-combined.img with MBR)
QEMUOPTS_SH_LA = -kernel kernel-la-sh -m 1G -serial stdio -display none -smp 1
QEMUOPTS_SH_LA += -drive file=fs-la-sh-combined.img,if=none,format=raw,id=x0
QEMUOPTS_SH_LA += -device virtio-blk-pci,drive=x0
QEMUOPTS_SH_LA += -no-reboot
QEMUOPTS_SH_LA += -rtc base=utc

qemu: kernel-rv sdcard-rv.img
	$(QEMU_RV) $(QEMUOPTS_RV)

qemu-la: kernel-la sdcard-la.img
	$(QEMU_LA) $(QEMUOPTS_LA)

# New qemu targets for sh variant
xv6fs.img: tools/mkfs_xv6fs.c
	gcc tools/mkfs_xv6fs.c -o mkfs_xv6fs && ./mkfs_xv6fs xv6fs.img 1000 && rm -f mkfs_xv6fs

qemu-sh: kernel-rv-sh fs-rv-sh.img fat32.img xv6fs.img ext2.img
	$(QEMU_RV) $(QEMUOPTS_SH_RV)

qemu-la-sh: kernel-la-sh fs-la-sh-combined.img
	$(QEMU_LA) $(QEMUOPTS_SH_LA)

.gdbinit: .gdbinit.tmpl-riscv
	sed "s/:1234/:$(GDBPORT)/" < $^ > $@

qemu-gdb: kernel-rv .gdbinit
	@echo "*** Now run 'gdb' in another window." 1>&2
	$(QEMU_RV) $(QEMUOPTS_RV) -S $(QEMUGDB_RV)

qemu-gdb-la: kernel-la .gdbinit
	@echo "*** Now run 'gdb' in another window." 1>&2
	$(QEMU_LA) $(QEMUOPTS_LA) -S $(QEMUGDB_LA)

.PHONY: all qemu qemu-la qemu-gdb qemu-gdb-la clean tags qemu-sh qemu-la-sh vf2
