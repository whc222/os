#!/bin/bash
# mkpart.sh — create a disk image with MBR partition table
# Usage: mkpart.sh <output.img> <fs1.img> <type1> <sectors1> [<fs2.img> <type2> <sectors2> ...]
#
# Partition entries are written in order: dev=1, dev=2, ...
# Each partition starts at the next aligned boundary (2048-sector minimum)
# Types: 0x83=Linux, 0x0C=FAT32 LBA
#
# Example:
#   mkpart.sh combined.img fs.img 0x83 524288 fat32.img 0x0C 65536 xv6fs.img 0x83 4096

set -e

OUT="$1"
shift

if [ $# -lt 3 ] || [ $(($# % 3)) -ne 0 ]; then
    echo "Usage: $0 <output.img> <fs1.img> <type1> <sectors1> [<fs2.img> <type2> <sectors2> ...]" >&2
    exit 1
fi

N=$(($# / 3))
if [ "$N" -gt 4 ]; then
    echo "mkpart: MBR supports at most 4 primary partitions" >&2
    exit 1
fi

# Compute partition start LBAs
# Partitions start at sector 2048 and are aligned to 2048-sector boundaries
declare -a PART_LBA
declare -a PART_SIZE
declare -a PART_TYPE
declare -a PART_IMG

LBA=2048
for ((i=0; i<N; i++)); do
    img="$1"
    type="$2"
    size="$3"
    shift 3

    if [ ! -f "$img" ]; then
        echo "mkpart: input image not found: $img" >&2
        exit 1
    fi
    if ! [ "$size" -gt 0 ] 2>/dev/null; then
        echo "mkpart: invalid partition size for $img: $size" >&2
        exit 1
    fi

    img_bytes=$(wc -c < "$img")
    img_sectors=$(( (img_bytes + 511) / 512 ))
    if [ "$img_sectors" -gt "$size" ]; then
        echo "mkpart: $img needs $img_sectors sectors, partition has $size" >&2
        exit 1
    fi

    PART_IMG[$i]="$img"
    PART_TYPE[$i]="$type"
    PART_SIZE[$i]="$size"
    PART_LBA[$i]="$LBA"

    LBA=$((LBA + size))
    # Align next partition
    LBA=$(( ((LBA + 2047) / 2048) * 2048 ))
done

# Total image size in bytes
TOTAL_SECTORS="${PART_LBA[$((N-1))]}"
LAST_SIZE="${PART_SIZE[$((N-1))]}"
TOTAL_SECTORS=$((TOTAL_SECTORS + LAST_SIZE))
TOTAL_BYTES=$((TOTAL_SECTORS * 512))
TOTAL_MB=$(( (TOTAL_BYTES + 1048575) / 1048576 ))

echo "mkpart: creating ${TOTAL_MB}MB image with $N partitions"
echo "mkpart: total sectors=$TOTAL_SECTORS"

# Create empty image
dd if=/dev/zero of="$OUT" bs=1M count="$TOTAL_MB" status=none

# Build MBR binary (512 bytes)
MBR=$(mktemp)
dd if=/dev/zero of="$MBR" bs=512 count=1 status=none

# Write partition entries
OFF=446  # partition table starts at byte 446
for ((i=0; i<N; i++)); do
    lba="${PART_LBA[$i]}"
    size="${PART_SIZE[$i]}"
    type="${PART_TYPE[$i]}"

    # CHS: use 0xFEFFFF (standard for LBA disks) for start and end
    # status=0x00, start CHS=0xFEFFFF
    printf '\x00\xFE\xFF\xFF' | dd of="$MBR" bs=1 seek=$OFF conv=notrunc status=none
    # type
    printf "\\x$(printf '%02x' "$type")" | dd of="$MBR" bs=1 seek=$((OFF+4)) conv=notrunc status=none
    # end CHS=0xFEFFFF
    printf '\xFE\xFF\xFF' | dd of="$MBR" bs=1 seek=$((OFF+5)) conv=notrunc status=none
    # first LBA (little-endian uint32)
    printf "$(printf '%08x' "$lba" | sed 's/\(..\)\(..\)\(..\)\(..\)/\\x\4\\x\3\\x\2\\x\1/')" | dd of="$MBR" bs=1 seek=$((OFF+8)) conv=notrunc status=none
    # sectors (little-endian uint32)
    printf "$(printf '%08x' "$size" | sed 's/\(..\)\(..\)\(..\)\(..\)/\\x\4\\x\3\\x\2\\x\1/')" | dd of="$MBR" bs=1 seek=$((OFF+12)) conv=notrunc status=none

    echo "mkpart: dev=$((i+1)) type=$type lba=$lba sectors=$size img=${PART_IMG[$i]}"

    OFF=$((OFF + 16))
done

# Write MBR signature 0x55 0xAA at bytes 510-511
printf '\x55\xAA' | dd of="$MBR" bs=1 seek=510 conv=notrunc status=none

# Copy MBR to image
dd if="$MBR" of="$OUT" bs=512 count=1 conv=notrunc status=none

# Copy filesystem images into partitions
for ((i=0; i<N; i++)); do
    lba="${PART_LBA[$i]}"
    img="${PART_IMG[$i]}"
    echo "mkpart: writing $img to partition $((i+1)) at LBA $lba"
    dd if="$img" of="$OUT" bs=512 seek="$lba" conv=notrunc status=none
done

rm -f "$MBR"
echo "mkpart: $OUT ready"
