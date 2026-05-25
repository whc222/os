// LoongArch virtio-blk-pci driver — multi-disk support
#include "types.h"
#include "dev/pci/pci.h"
#include "dev/virtio.h"
#include "dev/pci/virtio_pci.h"
#include "defs.h"
#include "hal/blkdev.h"

#define NDISK 2

struct disk {
    char pages[2 * PGSIZE];
    struct VRingDesc *desc;
    uint16 *avail;
    struct UsedArea *used;
    char free[NUM];
    uint16 used_idx;
    struct { struct buf *b; char status; } info[NUM];
    struct spinlock vdisk_lock;
} __attribute__((aligned(PGSIZE)));

static struct disk disks[NDISK];
static virtio_pci_hw_t blk_hw[NDISK];
static int virtio_present[NDISK];

// Globals shared with kernel/drive/la/pci.c (names must match!)
uint64 pci_base1, pci_base2;
unsigned char bus1, device1, function1;
unsigned char bus2, device2, function2;

// ---- PCI probe (called from boot/main.c) ----

void virtio_probe(void) {
    pci_base1 = pci_device_probe(0x1af4, 0x1001);
    pci_base2 = pci_device_probe(0x1af4, 0x1001);
}

// ---- PCI device init ----

static void pci_device_init_one(struct disk *dk, uint64 pci_base,
    unsigned char bus, unsigned char dev, unsigned char func) {
    pci_map(bus, dev, func, dk->pages);
    unsigned int val = pci_config_read16(pci_base + PCI_STATUS_COMMAND);
    val |= PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER | PCI_COMMAND_IO;
    pci_config_write16(pci_base + PCI_STATUS_COMMAND, val);

    uint64 off = (bus << 16) | (dev << 11) | (func << 8);
    volatile uint32 *ecam = (volatile uint32 *)(PCIE0_ECAM + off);
    for (int i = 0; i < 6; i++) {
        uint32 old = ecam[4 + i];
        if (old & 0x1) continue;
        if (old & 0x4) {
            ecam[4 + i] = 0xffffffff;
            ecam[4 + i + 1] = 0xffffffff;
            __sync_synchronize();
            uint64 sz = ((uint64)ecam[4 + i + 1] << 32) | ecam[4 + i];
            sz = ~(sz & 0xFFFFFFFFFFFFFFF0) + 1;
            uint64 mem_addr = pci_alloc_mmio(sz);
            ecam[4 + i] = (uint32)(mem_addr);
            ecam[4 + i + 1] = (uint32)(mem_addr >> 32);
            __sync_synchronize();
            i++;
        }
    }
}

// ---- Init one virtio-blk device ----

static int virtio_init_one(int di, uint64 base) {
    struct disk *dk = &disks[di];
    virtio_pci_hw_t *hw = &blk_hw[di];

    if (!base) { printf("virtio-blk-pci: disk %d not found\n", di + 1); return -1; }

    virtio_pci_read_caps(hw, base, 0);

    virtio_pci_set_status(hw, 0);
    uint8 status = VIRTIO_STAT_ACKNOWLEDGE;
    virtio_pci_set_status(hw, status);
    status |= VIRTIO_STAT_DRIVER;
    virtio_pci_set_status(hw, status);

    uint64 features = virtio_pci_get_device_features(hw);
    features &= ~(1 << VIRTIO_BLK_F_RO | VIRTIO_BLK_F_SCSI | VIRTIO_BLK_F_CONFIG_WCE |
                  VIRTIO_BLK_F_MQ | VIRTIO_F_ANY_LAYOUT | VIRTIO_F_EVENT_IDX |
                  VIRTIO_F_INDIRECT_DESC);
    virtio_pci_set_driver_features(hw, features);

    status |= VIRTIO_STAT_FEATURES_OK;
    virtio_pci_set_status(hw, status);
    if (!(virtio_pci_get_status(hw) & VIRTIO_STAT_FEATURES_OK))
        { printf("disk %d FEATURES_OK unset\n", di + 1); return -1; }
    if (virtio_pci_get_queue_enable(hw, 0))
        { printf("disk %d queue already enabled\n", di + 1); return -1; }

    uint32 max = virtio_pci_get_queue_size(hw, 0);
    if (max == 0 || max < NUM) { printf("disk %d queue too small\n", di + 1); return -1; }

    initlock(&dk->vdisk_lock, "virtio_disk");
    virtio_pci_set_queue_size(hw, 0, NUM);
    memset(dk->pages, 0, sizeof(dk->pages));
    dk->desc = (struct VRingDesc *)dk->pages;
    dk->avail = (uint16 *)(((char *)dk->desc) + NUM * sizeof(struct VRingDesc));
    dk->used = (struct UsedArea *)(dk->pages + PGSIZE);
    for (int i = 0; i < NUM; i++) dk->free[i] = 1;

    virtio_pci_set_queue_addr2(hw, 0, dk->desc, dk->avail, dk->used);
    virtio_pci_set_queue_enable(hw, 0);
    virtio_pci_set_status(hw, status | VIRTIO_STAT_DRIVER_OK);
    virtio_present[di] = 1;
    printf("virtio-blk-pci: disk %d ready\n", di + 1);
    return 0;
}

void virtio_disk_init(void) {
    pci_device_init_one(&disks[0], pci_base1, bus1, device1, function1);
    virtio_init_one(0, pci_base1);
    pci_device_init_one(&disks[1], pci_base2, bus2, device2, function2);
    virtio_init_one(1, pci_base2);
}

// ---- Descriptor ops (per-disk) ----

static int alloc_desc(struct disk *dk) {
    for (int i = 0; i < NUM; i++)
        if (dk->free[i]) { dk->free[i] = 0; return i; }
    return -1;
}
static void free_desc(struct disk *dk, int i) {
    if (i >= NUM) panic("free_desc");
    if (dk->free[i]) panic("free_desc: double free");
    dk->desc[i].addr = 0; dk->desc[i].len = 0;
    dk->desc[i].flags = 0; dk->desc[i].next = 0;
    dk->free[i] = 1;
    wakeup(&dk->free[0]);
}
static void free_chain(struct disk *dk, int i) {
    while (1) {
        int flag = dk->desc[i].flags, nxt = dk->desc[i].next;
        free_desc(dk, i);
        if (flag & VRING_DESC_F_NEXT) i = nxt; else break;
    }
}
static int alloc3_desc(struct disk *dk, int *idx) {
    for (int i = 0; i < 3; i++) {
        idx[i] = alloc_desc(dk);
        if (idx[i] < 0) { for (int j = 0; j < i; j++) free_desc(dk, idx[j]); return -1; }
    }
    return 0;
}

// ---- Public read/write ----

void virtio_disk_rw(struct buf *b, int write) {
    int di = (b->dev >= 1 && b->dev <= NDISK) ? b->dev - 1 : 0;
    struct disk *dk = &disks[di];
    virtio_pci_hw_t *hw = &blk_hw[di];
    uint64 sector = b->blockno;

    acquire(&dk->vdisk_lock);
    int idx[3];
    while (alloc3_desc(dk, idx) != 0) sleep(&dk->free[0], &dk->vdisk_lock);

    struct virtio_blk_outhdr { uint32 type; uint32 reserved; uint64 sector; } buf0;
    buf0.type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
    buf0.reserved = 0;
    buf0.sector  = sector;

    dk->desc[idx[0]].addr  = PA2VA((uint64)kwalkaddr((uint64)&buf0));
    dk->desc[idx[0]].len   = sizeof(buf0);
    dk->desc[idx[0]].flags = VRING_DESC_F_NEXT;
    dk->desc[idx[0]].next  = idx[1];

    dk->desc[idx[1]].addr  = VIRT2PHY((uint64)b->data);
    dk->desc[idx[1]].len   = BSIZE;
    dk->desc[idx[1]].flags = (write ? 0 : VRING_DESC_F_WRITE) | VRING_DESC_F_NEXT;
    dk->desc[idx[1]].next  = idx[2];

    dk->info[idx[0]].status = 0;
    dk->desc[idx[2]].addr   = VIRT2PHY((uint64)&dk->info[idx[0]].status);
    dk->desc[idx[2]].len    = 1;
    dk->desc[idx[2]].flags  = VRING_DESC_F_WRITE;
    dk->desc[idx[2]].next   = 0;

    b->disk = 1;
    dk->info[idx[0]].b = b;

    dk->avail[2 + (dk->avail[1] % NUM)] = idx[0];
    __sync_synchronize();
    dk->avail[1]++;
    virtio_pci_set_queue_notify(hw, 0);
    while (!virtio_pci_clear_isr(hw));

    int id = dk->used->elems[dk->used_idx].id;
    if (dk->info[id].status != 0) panic("virtio_disk_intr status");
    wakeup(dk->info[id].b);
    dk->used_idx = (dk->used_idx + 1) % NUM;
    b->disk = 0;
    dk->info[idx[0]].b = 0;
    free_chain(dk, idx[0]);
    release(&dk->vdisk_lock);
}

void virtio_disk_intr(void) {
    dsb();
    for (int di = 0; di < NDISK; di++) {
        if (!virtio_present[di]) continue;
        struct disk *dk = &disks[di];
        virtio_pci_hw_t *hw = &blk_hw[di];
        virtio_pci_clear_isr(hw);
        while ((dk->used_idx % NUM) != (dk->used->id % NUM)) {
            int id = dk->used->elems[dk->used_idx].id;
            if (dk->info[id].status != 0) panic("virtio_disk_intr status");
            dk->info[id].b->disk = 0;
            wakeup(dk->info[id].b);
            dk->used_idx = (dk->used_idx + 1) % NUM;
        }
    }
}

// ---- HAL ops ----

static struct hal_blkdev_ops la_blkdev_ops = {
    .init         = virtio_disk_init,
    .rw           = virtio_disk_rw,
    .intr_handler = virtio_disk_intr,
};

void hal_blkdev_init_la(void) {
    hal_blkdev_register(&la_blkdev_ops);
}
