#pragma once

#include "types.h"
#include "fs/vfs/fs.h"

#define XV6FS_MAGIC 0x58463600

#define XV6FS_BSIZE 512
#define NDIRECT   12
#define NINDIRECT (XV6FS_BSIZE / sizeof(uint32))
#define MAXFILE   (NDIRECT + NINDIRECT)

#define XV6FS_T_FREE   0
#define XV6FS_T_FILE   1
#define XV6FS_T_DIR    2
#define XV6FS_T_DEVICE 3

#define XV6FS_ROOT_INO 1
#define XV6FS_DIRSIZ   14

// On-disk superblock
struct xv6fs_superblock {
    uint32 magic;
    uint32 size;       // total blocks in filesystem
    uint32 ninodes;
    uint32 inodestart; // block number of inode table
    uint32 bmapstart;  // block number of free block bitmap
    uint32 datastart;  // block number of data area
};

// On-disk inode (exactly 64 bytes)
struct xv6fs_dinode {
    uint16 type;
    uint16 nlink;
    uint32 size;
    uint32 addrs[NDIRECT + 1];  // NDIRECT direct + 1 indirect
};

// Directory entry (16 bytes)
struct xv6fs_dirent {
    uint16 inum;
    char   name[XV6FS_DIRSIZ];
};

// In-memory inode data
struct xv6fs_inode {
    uint16 inum;
    struct xv6fs_dinode dinode;
    int valid;
};

extern struct filesystem_op xv6fs_op;
