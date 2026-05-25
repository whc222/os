#pragma once

#include "fs/vfs/fs.h"

extern struct filesystem_op fat32_fs_op;

int vfs_fat_init(void);
