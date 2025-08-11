#!/bin/bash

# 创建 EXT4 RAMDisk 镜像并转换为 C 头文件

set -e  # 遇到错误立即退出

IMG_SIZE=8   # 8MB ramdisk
IMG_FILE=ramdisk.img
HEADER_FILE=include/ramdisk_img.h
MNT_DIR=ramdisk_mnt

echo "=== Creating ${IMG_SIZE}MB RAMDisk image for VF2 ==="

# 清理之前的文件
rm -f $IMG_FILE $HEADER_FILE
umount $MNT_DIR 2>/dev/null || true
rm -rf $MNT_DIR

# 1. 创建空镜像文件
echo "Step 1: Creating ${IMG_SIZE}MB disk image..."
dd if=/dev/zero of=$IMG_FILE bs=1M count=$IMG_SIZE

# 2. 格式化为 EXT4 (与 lwext4 兼容)
echo "Step 2: Formatting with EXT4..."
mkfs.ext4 -O ^metadata_csum -F -b 4096 -L ramdisk $IMG_FILE

# 3. 挂载并复制用户程序
echo "Step 3: Mounting and copying user programs..."
mkdir -p $MNT_DIR
# Prefer loopback mount, fall back if needed
mount $IMG_FILE $MNT_DIR

# 复制 README
if [ -f "README" ]; then
    cp README $MNT_DIR/
fi

# 复制用户程序 (RISC-V 版本)
echo "Copying user programs..."
for prog in user/_*-rv; do
    if [ -f "$prog" ]; then
        name=$(basename "$prog" | sed 's/^_//' | sed 's/-rv$//')
        echo "  Copying $prog -> $name"
        cp "$prog" $MNT_DIR/"$name"
    fi
done

# 列出复制的文件
echo "Files in ramdisk:"
ls -la $MNT_DIR/

# 确保提供 /sh（二次保障）
if [ -f "user/_sh-rv" ]; then
    if [ ! -f "$MNT_DIR/sh" ]; then
        echo "Ensuring /sh exists: copying user/_sh-rv -> sh"
        cp user/_sh-rv $MNT_DIR/sh
    fi
fi

# 可选：提供 init-sh 作为 /sh 的替代测试入口
if [ -f "user/_init-sh-rv" ]; then
    echo "Copying user/_init-sh-rv -> init-sh (optional)"
    cp user/_init-sh-rv $MNT_DIR/init-sh
fi

# Ensure /init exists (initcode execs "/init"). Use sh as init.
if [ -f "$MNT_DIR/sh" ]; then
    echo "Creating /init from /sh"
    cp "$MNT_DIR/sh" "$MNT_DIR/init"
else
    # Try fallback: if there's an init binary already built, copy it
    if [ -f "user/_init-rv" ]; then
        echo "Copying user/_init-rv -> init"
        cp "user/_init-rv" "$MNT_DIR/init"
    fi
fi

# 4. 卸载文件系统
echo "Step 4: Unmounting..."
umount $MNT_DIR
rm -rf $MNT_DIR

# 5. 转换为 C 头文件
echo "Step 5: Converting to C header file..."
# 使用hexdump替代xxd；按原接口生成可被其它文件extern引用的符号
echo "#ifndef RAMDISK_IMG_H" > $HEADER_FILE
echo "#define RAMDISK_IMG_H" >> $HEADER_FILE
echo >> $HEADER_FILE
echo "unsigned char ramdisk_img[] = {" >> $HEADER_FILE
hexdump -v -e '16/1 "0x%02x, " "\n"' $IMG_FILE | sed 's/0x  /0x00/g' | sed 's/, $//' >> $HEADER_FILE
echo "};" >> $HEADER_FILE
echo "unsigned int ramdisk_img_len = $(stat -c%s $IMG_FILE);" >> $HEADER_FILE
echo >> $HEADER_FILE
echo '#endif /* RAMDISK_IMG_H */' >> $HEADER_FILE

echo "=== RAMDisk creation completed ==="
echo "Generated: $HEADER_FILE"
echo "Image size: $(stat -c%s $IMG_FILE) bytes"

# 清理临时文件
rm -f $IMG_FILE

echo "RAMDisk ready for VF2 build!"