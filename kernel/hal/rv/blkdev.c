//
// driver for qemu's virtio disk device.
// uses qemu's mmio interface to virtio.
// supports up to 2 disks via VIRTIO0 and VIRTIO1.
//
// qemu ... -drive file=fs.img,if=none,format=raw,id=x0
//   -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
//   -drive file=fat32.img,if=none,format=raw,id=x1
//   -device virtio-blk-device,drive=x1,bus=virtio-mmio-bus.0
//

#include "types.h"
#include "hal/arch.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include <lock/lock.h>
#include <fs/vfs/fs.h>
#include <fs/buf.h>
#include "dev/virtio.h"

#define R(r, base) ((volatile uint32 *)((base) + (r)))

#define NDISK 3

static uint64 virtio_base[NDISK] = { VIRTIO0, VIRTIO1, VIRTIO2 };
static int virtio_present[NDISK];

static struct disk {
    // memory for virtio descriptors &c for queue 0.
    // this is a global instead of allocated because it must
    // be multiple contiguous pages, which kalloc()
    // doesn't support, and page aligned.
    char pages[2 * PGSIZE];
    struct VRingDesc *desc;
    uint16 *avail;
    struct UsedArea *used;

    // our own book-keeping.
    char free[NUM];   // is a descriptor free?
    uint16 used_idx;  // we've looked this far in used[2..NUM].

    // track info about in-flight operations,
    // for use when completion interrupt arrives.
    // indexed by first descriptor index of chain.
    struct {
        struct buf *b;
        char status;
    } info[NUM];

    struct spinlock vdisk_lock;

} __attribute__((aligned(PGSIZE))) disks[NDISK];

static int virtio_init_one(int idx) {
    uint32 status = 0;
    uint64 base = virtio_base[idx];
    struct disk *disk = &disks[idx];

    initlock(&disk->vdisk_lock, "virtio_disk");

    if (*R(VIRTIO_MMIO_MAGIC_VALUE, base) != 0x74726976 ||
        *R(VIRTIO_MMIO_VERSION, base) != 1 ||
        *R(VIRTIO_MMIO_DEVICE_ID, base) != 2 ||
        *R(VIRTIO_MMIO_VENDOR_ID, base) != 0x554d4551) {
        virtio_present[idx] = 0;
        return -1;  // no device at this slot
    }

    status |= VIRTIO_CONFIG_S_ACKNOWLEDGE;
    *R(VIRTIO_MMIO_STATUS, base) = status;

    status |= VIRTIO_CONFIG_S_DRIVER;
    *R(VIRTIO_MMIO_STATUS, base) = status;

    // negotiate features
    uint64 features = *R(VIRTIO_MMIO_DEVICE_FEATURES, base);
    features &= ~(1 << VIRTIO_BLK_F_RO);
    features &= ~(1 << VIRTIO_BLK_F_SCSI);
    features &= ~(1 << VIRTIO_BLK_F_CONFIG_WCE);
    features &= ~(1 << VIRTIO_BLK_F_MQ);
    features &= ~(1 << VIRTIO_F_ANY_LAYOUT);
    features &= ~(1 << VIRTIO_RING_F_EVENT_IDX);
    features &= ~(1 << VIRTIO_RING_F_INDIRECT_DESC);
    *R(VIRTIO_MMIO_DRIVER_FEATURES, base) = features;

    // tell device that feature negotiation is complete.
    status |= VIRTIO_CONFIG_S_FEATURES_OK;
    *R(VIRTIO_MMIO_STATUS, base) = status;

    // tell device we're completely ready.
    status |= VIRTIO_CONFIG_S_DRIVER_OK;
    *R(VIRTIO_MMIO_STATUS, base) = status;

    *R(VIRTIO_MMIO_GUEST_PAGE_SIZE, base) = PGSIZE;

    // initialize queue 0.
    *R(VIRTIO_MMIO_QUEUE_SEL, base) = 0;
    uint32 max = *R(VIRTIO_MMIO_QUEUE_NUM_MAX, base);
    if (max == 0) return -1;
    if (max < NUM) return -1;
    *R(VIRTIO_MMIO_QUEUE_NUM, base) = NUM;
    memset(disk->pages, 0, sizeof(disk->pages));
    *R(VIRTIO_MMIO_QUEUE_PFN, base) = ((uint64)disk->pages) >> PGSHIFT;

    disk->desc = (struct VRingDesc *)disk->pages;
    disk->avail = (uint16 *)(((char *)disk->desc) + NUM * sizeof(struct VRingDesc));
    disk->used = (struct UsedArea *)(disk->pages + PGSIZE);

    for (int i = 0; i < NUM; i++) disk->free[i] = 1;

    virtio_present[idx] = 1;
    printf("virtio_disk_init: disk %d at 0x%p\n", idx + 1, (void *)base);
    return 0;
}

void virtio_disk_init(void) {
    for (int i = 0; i < NDISK; i++) {
        if (virtio_init_one(i) < 0)
            printf("virtio_disk_init: no disk at slot %d\n", i + 1);
    }
}

// find a free descriptor, mark it non-free, return its index.
static int alloc_desc(struct disk *disk) {
    for (int i = 0; i < NUM; i++) {
        if (disk->free[i]) {
            disk->free[i] = 0;
            return i;
        }
    }
    return -1;
}

// mark a descriptor as free.
static void free_desc(struct disk *disk, int i) {
    if (i >= NUM) panic("virtio_disk_intr 1");
    if (disk->free[i]) panic("virtio_disk_intr 2");
    disk->desc[i].addr = 0;
    disk->desc[i].len = 0;
    disk->desc[i].flags = 0;
    disk->desc[i].next = 0;
    disk->free[i] = 1;
    wakeup(&disk->free[0]);
}

// free a chain of descriptors.
static void free_chain(struct disk *disk, int i) {
    while (1) {
        int flag = disk->desc[i].flags;
        int nxt = disk->desc[i].next;
        free_desc(disk, i);
        if (flag & VRING_DESC_F_NEXT)
            i = nxt;
        else
            break;
    }
}

static int alloc3_desc(struct disk *disk, int *idx) {
    for (int i = 0; i < 3; i++) {
        idx[i] = alloc_desc(disk);
        if (idx[i] < 0) {
            for (int j = 0; j < i; j++) free_desc(disk, idx[j]);
            return -1;
        }
    }
    return 0;
}

void virtio_disk_rw(struct buf *b, int write) {
    uint64 sector = b->blockno;

    // device 1 → disks[0], device 2 → disks[1]
    int di = (b->dev >= 1 && b->dev <= NDISK) ? (b->dev - 1) : 0;
    if (!virtio_present[di]) panic("virtio_disk_rw: no disk");
    struct disk *disk = &disks[di];
    uint64 base = virtio_base[di];

    acquire(&disk->vdisk_lock);

    // the spec says that legacy block operations use three
    // descriptors: one for type/reserved/sector, one for
    // the data, one for a 1-byte status result.

    // allocate the three descriptors.
    int idx[3];
    while (1) {
        if (alloc3_desc(disk, idx) == 0) {
            break;
        }
        sleep(&disk->free[0], &disk->vdisk_lock);
    }

    // format the three descriptors.
    // qemu's virtio-blk.c reads them.

    struct virtio_blk_outhdr {
        uint32 type;
        uint32 reserved;
        uint64 sector;
    } buf0;

    if (write)
        buf0.type = VIRTIO_BLK_T_OUT;  // write the disk
    else
        buf0.type = VIRTIO_BLK_T_IN;  // read the disk
    buf0.reserved = 0;
    buf0.sector = sector;

    // buf0 is on a kernel stack, which is not direct mapped,
    // thus the call to kvmpa().
    disk->desc[idx[0]].addr = (uint64)kwalkaddr((uint64)&buf0);
    disk->desc[idx[0]].len = sizeof(buf0);
    disk->desc[idx[0]].flags = VRING_DESC_F_NEXT;
    disk->desc[idx[0]].next = idx[1];

    disk->desc[idx[1]].addr = (uint64)b->data;
    disk->desc[idx[1]].len = BSIZE;
    if (write)
        disk->desc[idx[1]].flags = 0;  // device reads b->data
    else
        disk->desc[idx[1]].flags = VRING_DESC_F_WRITE;  // device writes b->data
    disk->desc[idx[1]].flags |= VRING_DESC_F_NEXT;
    disk->desc[idx[1]].next = idx[2];

    disk->info[idx[0]].status = 0;
    disk->desc[idx[2]].addr = (uint64)&disk->info[idx[0]].status;
    disk->desc[idx[2]].len = 1;
    disk->desc[idx[2]].flags = VRING_DESC_F_WRITE;  // device writes the status
    disk->desc[idx[2]].next = 0;

    // record struct buf for virtio_disk_intr().
    b->disk = 1;
    disk->info[idx[0]].b = b;

    // avail[0] is flags
    // avail[1] tells the device how far to look in avail[2...].
    // avail[2...] are desc[] indices the device should process.
    // we only tell device the first index in our chain of descriptors.
    disk->avail[2 + (disk->avail[1] % NUM)] = idx[0];
    __sync_synchronize();
    disk->avail[1] = disk->avail[1] + 1;

    *R(VIRTIO_MMIO_QUEUE_NOTIFY, base) = 0;  // value is queue number

    // Wait for virtio_disk_intr() to say request has finished.
    while (b->disk == 1) {
        sleep(b, &disk->vdisk_lock);
    }

    disk->info[idx[0]].b = 0;
    free_chain(disk, idx[0]);

    release(&disk->vdisk_lock);
}

void virtio_disk_intr(void) {
    // handle interrupts from both disks
    for (int di = 0; di < NDISK; di++) {
        if (!virtio_present[di]) continue;
        struct disk *disk = &disks[di];
        uint64 base = virtio_base[di];

        uint32 isr = *R(VIRTIO_MMIO_INTERRUPT_STATUS, base);
        if (!(isr & 0x3)) continue;

        acquire(&disk->vdisk_lock);

        while ((disk->used_idx % NUM) != (disk->used->id % NUM)) {
            int id = disk->used->elems[disk->used_idx].id;

            if (disk->info[id].status != 0) panic("virtio_disk_intr status");

            disk->info[id].b->disk = 0;  // disk is done with buf
            wakeup(disk->info[id].b);

            disk->used_idx = (disk->used_idx + 1) % NUM;
        }
        *R(VIRTIO_MMIO_INTERRUPT_ACK, base) = isr & 0x3;

        release(&disk->vdisk_lock);
    }
}

#include "hal/blkdev.h"

static struct hal_blkdev_ops rv_blkdev_ops = {
    .init         = virtio_disk_init,
    .rw           = virtio_disk_rw,
    .intr_handler = virtio_disk_intr,
};

void hal_blkdev_init_rv(void) {
    hal_blkdev_register(&rv_blkdev_ops);
}
