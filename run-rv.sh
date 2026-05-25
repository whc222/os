#!/bin/bash
cd /home/karry/os
qemu-system-riscv64 \
-machine virt -bios default \
-kernel kernel-rv-sh \
-m 1G -smp 1 -nographic \
-drive file=fs-rv-sh.img,if=none,format=raw,id=x0 \
-device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0 \
-drive file=fat32.img,if=none,format=raw,id=x1 \
-device virtio-blk-device,drive=x1,bus=virtio-mmio-bus.1 \
-rtc base=utc
