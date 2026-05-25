#ifndef FS_PART_H
#define FS_PART_H

#include "types.h"

#define PART_MAX 5

void part_init(void);
uint32 part_lba_offset(int dev);
uint32 part_sector_count(int dev);
int part_contains(int dev, uint32 sector, uint32 count);

#endif
