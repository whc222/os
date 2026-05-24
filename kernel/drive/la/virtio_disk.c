#include "types.h"
#include "dev/pci/pci.h"
#include "dev/virtio.h"
#include "dev/pci/virtio_pci.h"
#include "defs.h"

unsigned char bus1;
unsigned char device1;
unsigned char function1;
unsigned char bus2;
unsigned char device2;
unsigned char function2;

uint8 gs_blk_buf[3 * 4096] __attribute__((aligned(4096))) = {0};
virtio_pci_hw_t gs_virtio_blk_hw = {0};
virtio_pci_hw_t gs_virtio_blk_hw2 = {0};

uint64 pci_base1;
uint64 pci_base2;

#define NDISK 2

static struct disk {
    char pages[2 * PGSIZE];
    struct VRingDesc *desc;
    uint16 *avail;
    struct UsedArea *used;

    char free[NUM];
    uint16 used_idx;

    struct {
        struct buf *b;
        char status;
    } info[NUM];

    struct spinlock vdisk_lock;
} __attribute__((aligned(PGSIZE))) disks[NDISK];

static virtio_pci_hw_t *blk_hw[NDISK] = { &gs_virtio_blk_hw, &gs_virtio_blk_hw2 };
static int virtio_present[NDISK];

void virtio_probe() {
    pci_base1 = pci_device_probe(0x1af4, 0x1001);
    pci_base2 = pci_device_probe(0x1af4, 0x1001);
}

void pci_device_init(uint64 pci_base, unsigned char bus, unsigned char device,
                     unsigned char function) {
    pci_map(bus, device, function, disks[0].pages);

    unsigned int val = 0;
    val = pci_config_read16(pci_base + PCI_STATUS_COMMAND);
    val |= PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER | PCI_COMMAND_IO;
    pci_config_write16(pci_base + PCI_STATUS_COMMAND, val);

    volatile uint32 *bar = (volatile uint32 *)(pci_base + 0x10);
    for (int i = 0; i < 6; i++) {
        uint32 old = bar[i];
        bar[i] = 0xffffffff;
        __sync_synchronize();
        uint32 sz = bar[i];
        bar[i] = old;
        __sync_synchronize();

        if (old & 0x4) {
            bar[i] = 0xffffffff;
            bar[i + 1] = 0xffffffff;
            __sync_synchronize();

            uint64 sz = ((uint64)bar[i + 1] << 32) | bar[i];
            sz = ~(sz & 0xFFFFFFFFFFFFFFF0) + 1;
            uint64 mem_addr = pci_alloc_mmio(sz);
            bar[i] = (uint32)(mem_addr);
            bar[i + 1] = (uint32)(mem_addr >> 32);
            __sync_synchronize();
            i++;
        }
    }
}

static int virtio_init_one(int di, uint64 pci_base,
                           unsigned char bus, unsigned char device,
                           unsigned char function) {
    struct disk *disk = &disks[di];
    virtio_pci_hw_t *hw = blk_hw[di];

    if (!pci_base) {
        printf("virtio-blk-pci device %d not found!\n", di);
        virtio_present[di] = 0;
        return -1;
    }

    pci_device_init(pci_base, bus, device, function);
    if (virtio_pci_read_caps(hw, pci_base, 0) < 0) {
        virtio_present[di] = 0;
        return -1;
    }

    virtio_pci_set_status(hw, 0);

    uint8 status = 0;
    status |= VIRTIO_STAT_ACKNOWLEDGE;
    virtio_pci_set_status(hw, status);
    status |= VIRTIO_STAT_DRIVER;
    virtio_pci_set_status(hw, status);

    uint64 features = virtio_pci_get_device_features(hw);
    features &= ~(1 << VIRTIO_BLK_F_RO);
    features &= ~(1 << VIRTIO_BLK_F_SCSI);
    features &= ~(1 << VIRTIO_BLK_F_CONFIG_WCE);
    features &= ~(1 << VIRTIO_BLK_F_MQ);
    features &= ~(1 << VIRTIO_F_ANY_LAYOUT);
    features &= ~(1 << VIRTIO_F_EVENT_IDX);
    features &= ~(1 << VIRTIO_F_INDIRECT_DESC);
    virtio_pci_set_driver_features(hw, features);

    status |= VIRTIO_STAT_FEATURES_OK;
    virtio_pci_set_status(hw, status);

    status = virtio_pci_get_status(hw);
    if (!(status & VIRTIO_STAT_FEATURES_OK)) {
        printf("virtio disk %d FEATURES_OK unset\n", di);
        return -1;
    }

    if (virtio_pci_get_queue_enable(hw, 0)) {
        printf("virtio disk %d should not be ready\n", di);
        return -1;
    }

    uint32 max = virtio_pci_get_queue_size(hw, 0);
    printf("virtio disk %d: queue_0 max size: %d\n", di, max);
    if (max == 0) {
        printf("virtio disk %d has no queue 0\n", di);
        return -1;
    }
    if (max < NUM) {
        printf("virtio disk %d max queue too short\n", di);
        return -1;
    }

    initlock(&disk->vdisk_lock, "virtio_disk");
    virtio_pci_set_queue_size(hw, 0, NUM);
    memset(disk->pages, 0, sizeof(disk->pages));
    disk->desc = (struct VRingDesc *)disk->pages;
    disk->avail = (uint16 *)(((char *)disk->desc) + NUM * sizeof(struct VRingDesc));
    disk->used = (struct UsedArea *)(disk->pages + PGSIZE);
    for (int i = 0; i < NUM; i++) disk->free[i] = 1;

    virtio_pci_set_queue_addr2(hw, 0, disk->desc, disk->avail, disk->used);
    virtio_pci_set_queue_enable(hw, 0);

    status |= VIRTIO_STAT_DRIVER_OK;
    virtio_pci_set_status(hw, status);
    virtio_present[di] = 1;
    printf("virtio_disk_init: disk %d ready\n", di);
    return 0;
}

void virtio_disk_init() {
    if (virtio_init_one(0, pci_base1, bus1, device1, function1) < 0)
        printf("virtio: no disk 0\n");
    if (virtio_init_one(1, pci_base2, bus2, device2, function2) < 0)
        printf("virtio: no disk 1\n");
}

static int alloc_desc(struct disk *disk) {
    for (int i = 0; i < NUM; i++) {
        if (disk->free[i]) {
            disk->free[i] = 0;
            return i;
        }
    }
    return -1;
}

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

    int di = (b->dev >= 1 && b->dev <= NDISK) ? (b->dev - 1) : 0;
    if (!virtio_present[di]) panic("virtio_disk_rw: no disk");
    struct disk *disk = &disks[di];
    virtio_pci_hw_t *hw = blk_hw[di];

    acquire(&disk->vdisk_lock);

    int idx[3];
    while (1) {
        if (alloc3_desc(disk, idx) == 0) {
            break;
        }
        sleep(&disk->free[0], &disk->vdisk_lock);
    }

    struct virtio_blk_outhdr {
        uint32 type;
        uint32 reserved;
        uint64 sector;
    } buf0;

    if (write)
        buf0.type = VIRTIO_BLK_T_OUT;
    else
        buf0.type = VIRTIO_BLK_T_IN;
    buf0.reserved = 0;
    buf0.sector = sector;

    disk->desc[idx[0]].addr = PA2VA((uint64)kwalkaddr((uint64)&buf0));
    disk->desc[idx[0]].len = sizeof(buf0);
    disk->desc[idx[0]].flags = VRING_DESC_F_NEXT;
    disk->desc[idx[0]].next = idx[1];

    disk->desc[idx[1]].addr = VIRT2PHY((uint64)b->data);
    disk->desc[idx[1]].len = BSIZE;
    if (write)
        disk->desc[idx[1]].flags = 0;
    else
        disk->desc[idx[1]].flags = VRING_DESC_F_WRITE;
    disk->desc[idx[1]].flags |= VRING_DESC_F_NEXT;
    disk->desc[idx[1]].next = idx[2];

    disk->info[idx[0]].status = 0;
    disk->desc[idx[2]].addr = VIRT2PHY((uint64)&disk->info[idx[0]].status);
    disk->desc[idx[2]].len = 1;
    disk->desc[idx[2]].flags = VRING_DESC_F_WRITE;
    disk->desc[idx[2]].next = 0;

    b->disk = 1;
    disk->info[idx[0]].b = b;

    disk->avail[2 + (disk->avail[1] % NUM)] = idx[0];
    __sync_synchronize();
    disk->avail[1]++;

    virtio_pci_set_queue_notify(hw, 0);

    while (!virtio_pci_clear_isr(hw));

    int id = disk->used->elems[disk->used_idx].id;

    if (disk->info[id].status != 0) panic("virtio_disk_intr status");

    wakeup(disk->info[id].b);

    disk->used_idx = (disk->used_idx + 1) % NUM;

    b->disk = 0;

    disk->info[idx[0]].b = 0;
    free_chain(disk, idx[0]);

    release(&disk->vdisk_lock);
}

void virtio_disk_intr(void) {
    for (int di = 0; di < NDISK; di++) {
        if (!virtio_present[di]) continue;
        struct disk *disk = &disks[di];
        virtio_pci_hw_t *hw = blk_hw[di];

        virtio_pci_clear_isr(hw);
        dsb();

        while ((disk->used_idx % NUM) != (disk->used->id % NUM)) {
            int id = disk->used->elems[disk->used_idx].id;

            if (disk->info[id].status != 0) panic("virtio_disk_intr status");

            disk->info[id].b->disk = 0;
            wakeup(disk->info[id].b);

            disk->used_idx = (disk->used_idx + 1) % NUM;
        }
    }
}
