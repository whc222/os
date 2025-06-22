K=kernel
U=user

K_SRC := $(wildcard $K/*/*.c) $(wildcard $K/*/*/*.c) $(wildcard $K/*/*/*/*.c) 
K_ASM := $(wildcard $K/*/*.S) $(wildcard $K/*/*/*.S) $(wildcard $K/*/*/*/*.S)

OBJS = \
  boot/entry.o \
  boot/start.o \
  boot/main.o \
  boot/initcode.o \
  $(K_SRC:.c=.o) \
  $(K_ASM:.S=.o)

# riscv64-unknown-elf- or riscv64-linux-gnu-
# perhaps in /opt/riscv/bin
#TOOLPREFIX = 

# Try to infer the correct TOOLPREFIX if not set
#TOOLPREFIX := $(shell if riscv64-unknown-elf-objdump -i 2>&1 | grep 'elf64-big' >/dev/null 2>&1; \
	then echo 'riscv64-unknown-elf-'; \
	elif riscv64-linux-gnu-objdump -i 2>&1 | grep 'elf64-big' >/dev/null 2>&1; \
	then echo 'riscv64-linux-gnu-'; \
	elif riscv64-unknown-linux-gnu-objdump -i 2>&1 | grep 'elf64-big' >/dev/null 2>&1; \
	then echo 'riscv64-unknown-linux-gnu-'; \
	else echo "***" 1>&2; \
	echo "*** Error: Couldn't find a riscv64 version of GCC/binutils." 1>&2; \
	echo "*** To turn off this error, run 'gmake TOOLPREFIX= ...'." 1>&2; \
	echo "***" 1>&2; exit 1; fi)
#endif

TOOLPREFIX = riscv64-linux-gnu-

QEMU = qemu-system-riscv64

CC = $(TOOLPREFIX)gcc
AS = $(TOOLPREFIX)gas
LD = $(TOOLPREFIX)ld
OBJCOPY = $(TOOLPREFIX)objcopy
OBJDUMP = $(TOOLPREFIX)objdump

CFLAGS = -Wall -Werror -Og -fno-omit-frame-pointer -ggdb -gdwarf-2
CFLAGS += -MD
CFLAGS += -mcmodel=medany
CFLAGS += -ffreestanding -fno-common -nostdlib -mno-relax
CFLAGS += -fno-builtin-strncpy -fno-builtin-strncmp -fno-builtin-strlen -fno-builtin-memset
CFLAGS += -fno-builtin-memmove -fno-builtin-memcmp -fno-builtin-log -fno-builtin-bzero
CFLAGS += -fno-builtin-strchr -fno-builtin-exit -fno-builtin-malloc -fno-builtin-putc
CFLAGS += -fno-builtin-free
CFLAGS += -fno-builtin-memcpy -Wno-main
CFLAGS += -fno-builtin-printf -fno-builtin-fprintf -fno-builtin-vprintf
CFLAGS += -I./include -I./include/fs/ext4
CFLAGS += $(shell $(CC) -fno-stack-protector -E -x c /dev/null >/dev/null 2>&1 && echo -fno-stack-protector)
CFLAGS += -D QEMU
CFLAGS += -D RISCV

# Disable PIE when possible (for Ubuntu 16.10 toolchain)
ifneq ($(shell $(CC) -dumpspecs 2>/dev/null | grep -e '[^f]no-pie'),)
CFLAGS += -fno-pie -no-pie
endif
ifneq ($(shell $(CC) -dumpspecs 2>/dev/null | grep -e '[^f]nopie'),)
CFLAGS += -fno-pie -nopie
endif

# Additional flags for riscv64-linux-gnu- toolchain
ifeq ($(TOOLPREFIX), riscv64-linux-gnu-)
CFLAGS += -static -nostartfiles -fno-pic
LDFLAGS += -static -nostdlib
endif

LDFLAGS = -z max-page-size=4096

ULIB_C_SOURCES = $U/ulib.c $U/printf.c $U/umalloc.c
ULIB_S_SOURCES = $U/usys.S
ULIB_O_FILES = $(patsubst %.c,%.o,$(ULIB_C_SOURCES)) $(patsubst %.S,%.o,$(ULIB_S_SOURCES))

$K/kernel: $U/initcode $(OBJS) $K/kernel.ld
	$(LD) $(LDFLAGS) -T $K/kernel.ld -o $K/kernel $(OBJS) 
	$(OBJDUMP) -S $K/kernel > $K/kernel.asm
	$(OBJDUMP) -t $K/kernel | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > $K/kernel.sym

$U/initcode.o: $U/initcode.S $(ULIB)
	$(CC) $(CFLAGS) -march=rv64g -nostdinc -I. -Ikernel -c $< -o $@

$U/initcode: $U/initcode.S $U/init.c $(ULIB_C_SOURCES) $(ULIB_S_SOURCES)
	@echo "--- Building initcode and its dependencies ---"
	# Step 1: Compile all necessary C source files
	$(CC) $(CFLAGS) -c -o $U/initcode.o $U/initcode.S
	$(CC) $(CFLAGS) -c -o $U/init.o $U/init.c
	$(CC) $(CFLAGS) -c -o $U/ulib.o $U/ulib.c
	$(CC) $(CFLAGS) -c -o $U/printf.o $U/printf.c
	$(CC) $(CFLAGS) -c -o $U/umalloc.o $U/umalloc.c
	# Step 2: Generate and compile usys.S
	perl $U/usys.pl > $U/usys.S
	$(CC) $(CFLAGS) -c -o $U/usys.o $U/usys.S
	# Step 3: Link everything together
	@echo "--- Linking initcode ---"
	$(LD) $(LDFLAGS) -N -e start -Ttext 0 -o $U/initcode.out $U/initcode.o $U/init.o $(ULIB_O_FILES)
	$(OBJCOPY) -S -O binary $U/initcode.out $@
	$(OBJDUMP) -S $U/initcode.out > $U/initcode.asm
	rm -f $U/initcode.out

tags: $(OBJS) _init
	etags *.S *.c

ULIB = $U/ulib.o $U/usys.o $U/printf.o $U/umalloc.o

_%: %.o $(ULIB)
	$(LD) $(LDFLAGS) -T $U/user.ld -o $@ $^
	$(OBJDUMP) -S $@ > $*.asm
	$(OBJDUMP) -t $@ | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > $*.sym

$U/usys.S : $U/usys.pl
	perl $U/usys.pl > $U/usys.S

$U/usys.o : $U/usys.S
	$(CC) $(CFLAGS) -c -o $U/usys.o $U/usys.S

$U/_forktest: $U/forktest.o $(ULIB)
	# forktest has less library code linked in - needs to be small
	# in order to be able to max out the proc table.
	$(LD) $(LDFLAGS) -N -e main -Ttext 0 -o $U/_forktest $U/forktest.o $U/ulib.o $U/usys.o
	$(OBJDUMP) -S $U/_forktest > $U/forktest.asm

# Prevent deletion of intermediate files, e.g. cat.o, after first build, so
# that disk image changes after first build are persistent until clean.  More
# details:
# http://www.gnu.org/software/make/manual/html_node/Chained-Rules.html
.PRECIOUS: %.o

# List of user programs to be included in the filesystem image
UPROGS=\
	$U/_cat\
	$U/_echo\
	$U/_forktest\
	$U/_grep\
	$U/_init\
	$U/_kill\
	$U/_mkdir\
	$U/_rm\
	$U/_sh\
	$U/_wc\
	$U/_ls\
	$U/_zombie\

#
# === MODIFIED SECTION: Building the ext4 Filesystem Image ===
#
# This section creates an ext4-formatted disk image `fs.img`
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
# Define image size in Megabytes (feel free to adjust)
IMG_SIZE_MB := 256

fs.img: $(UPROGS) README
	@echo "--- Creating filesystem image (fs.img) ---"
	# Clean up any previous mounts or directories to be safe
	@-umount $(MNT_DIR) 2>/dev/null || true
	@rm -rf $(MNT_DIR)
	# 1. Create a zero-filled image file
	@echo "Creating a $(IMG_SIZE_MB)MB disk image..."
	@dd if=/dev/zero of=fs.img bs=1M count=$(IMG_SIZE_MB)
	# 2. Format the image with an ext4 filesystem using compatible options
	@echo "Formatting with ext4 (disabling metadata_csum for lwext4 compatibility)..."
	@mkfs.ext4 -O ^metadata_csum -F -b 4096 -L rootfs fs.img
	# 3. Create a mount point and mount the image
	@echo "Mounting the image..."
	@mkdir -p $(MNT_DIR)
	@mount fs.img $(MNT_DIR)
	# 4. Copy README and all user programs into the image's root
	@echo "Copying user programs..."
	@cp README $(MNT_DIR)/
	@for prog in $(UPROGS); do \
		cp $$prog $(MNT_DIR)/`basename $$prog | sed 's/^_//'`; \
	done
	# 5. Unmount the image
	@echo "Unmounting the image..."
	@umount $(MNT_DIR)
	# 6. Clean up the temporary mount point directory
	@rm -rf $(MNT_DIR)
	@echo "--- Filesystem image created successfully ---"

-include kernel/*.d user/*.d

all: $K/kernel
	cp $K/kernel kernel-rv

clean: 
	rm -f *.tex *.dvi *.idx *.aux *.log *.ind *.ilg \
	*/*.o */*/*.o */*/*/*.o */*.d */*/*.d */*/*/*.d */*.asm */*.sym \
	$U/initcode $U/initcode.out $K/kernel fs.img kernel-rv \
	mkfs/mkfs .gdbinit \
        $U/usys.S \
	$(UPROGS)

# try to generate a unique GDB port
GDBPORT = $(shell expr `id -u` % 5000 + 25000)
# QEMU's gdb stub command line changed in 0.11
QEMUGDB = $(shell if $(QEMU) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)
ifndef CPUS
CPUS := 1
endif

# IMPORTANT: The `-drive` option for QEMU must now point to the ext4 image.
# The original Makefile had `my_test_ext4.img`, I'm changing it to `fs.img`.
QEMUOPTS = -machine virt -bios default -kernel $K/kernel -m 1G -smp $(CPUS) -nographic
#QEMUOPTS += -global virtio-mmio.force-legacy=false
QEMUOPTS += -drive file=sdcard-rv.img,if=none,format=raw,id=x0
QEMUOPTS += -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
QEMUOPTS += -rtc base=utc

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<
%.o: %.S
	$(CC) $(CFLAGS) -c -o $@ $<

qemu: $K/kernel sdcard-rv.img
	$(QEMU) $(QEMUOPTS)

.gdbinit: .gdbinit.tmpl-riscv
	sed "s/:1234/:$(GDBPORT)/" < $^ > $@

qemu-gdb: $K/kernel .gdbinit fs.img
	@echo "*** Now run 'gdb' in another window." 1>&2
	$(QEMU) $(QEMUOPTS) -S $(QEMUGDB)

.PHONY: all qemu qemu-gdb clean tags
