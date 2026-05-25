#!/bin/bash
cd /home/karry/os
qemu-system-loongarch64 \
-M virt -m 1G -nographic -smp 1 \
-kernel kernel-la-sh \
-drive file=fs-la-sh.img,if=none,format=raw,id=x0 \
-device virtio-blk-pci,drive=x0 \
-drive file=fat32.img,if=none,format=raw,id=x1 \
-device virtio-blk-pci,drive=x1 \
-no-reboot -rtc base=utc
