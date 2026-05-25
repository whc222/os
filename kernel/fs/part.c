#include "fs/part.h"
#include "fs/buf.h"
#include "defs.h"
#include "types.h"

struct mbr_entry {
    uint8  status;
    uint8  chs_start[3];
    uint8  type;
    uint8  chs_end[3];
    uint32 first_lba;
    uint32 sectors;
} __attribute__((packed));

static uint32 part_offset[PART_MAX];
static uint32 part_size[PART_MAX];

void part_init(void)
{
    for (int i = 0; i < PART_MAX; i++) {
        part_offset[i] = 0;
        part_size[i] = 0;
    }

    struct buf *b = bread(0, 0);

    if (b->data[510] != 0x55 || b->data[511] != 0xAA) {
        printf("part_init: no MBR signature found\n");
        brelse(b);
        return;
    }

    struct mbr_entry *entry = (struct mbr_entry *)(b->data + 446);
    for (int i = 0; i < 4; i++, entry++) {
        if (entry->first_lba == 0 || entry->sectors == 0)
            continue;
        int dev = i + 1;
        part_offset[dev] = entry->first_lba;
        part_size[dev] = entry->sectors;
        printf("part_init: dev=%d type=0x%x lba=%u sectors=%u\n",
               dev, entry->type, entry->first_lba, entry->sectors);
    }

    brelse(b);
}

uint32 part_lba_offset(int dev)
{
    if (dev < 0 || dev >= PART_MAX)
        return 0;
    return part_offset[dev];
}

uint32 part_sector_count(int dev)
{
    if (dev < 0 || dev >= PART_MAX)
        return 0;
    return part_size[dev];
}

int part_contains(int dev, uint32 sector, uint32 count)
{
    if (dev == 0)
        return 1;
    if (dev < 0 || dev >= PART_MAX)
        return 0;
    if (part_size[dev] == 0)
        return 0;
    if (count == 0)
        return 1;
    if (sector >= part_size[dev])
        return 0;
    return count <= part_size[dev] - sector;
}
