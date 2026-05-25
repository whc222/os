// Linux mkfs tool for xv6fs
// gcc -o mkfs_xv6fs tools/mkfs_xv6fs.c && ./mkfs_xv6fs xv6fs.img 10240
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>

#define BSIZE   512
#define NDIRECT 12
#define NINDIRECT (BSIZE / sizeof(uint32_t))

#define XV6FS_MAGIC    0x58463600
#define XV6FS_T_DIR    2
#define XV6FS_T_FILE   1
#define XV6FS_T_FREE   0
#define XV6FS_ROOT_INO 1
#define XV6FS_DIRSIZ   14

// On-disk structures (same as kernel)
struct xv6fs_superblock {
    uint32_t magic;
    uint32_t size;
    uint32_t ninodes;
    uint32_t inodestart;
    uint32_t bmapstart;
    uint32_t datastart;
};

struct xv6fs_dinode {
    uint16_t type;
    uint16_t nlink;
    uint32_t size;
    uint32_t addrs[NDIRECT + 1];
};

struct xv6fs_dirent {
    uint16_t inum;
    char name[XV6FS_DIRSIZ];
};

#define IPB (BSIZE / sizeof(struct xv6fs_dinode))
#define BPB (BSIZE * 8)

static void writesb(int fd, struct xv6fs_superblock *sb) {
    char buf[BSIZE];
    memset(buf, 0, BSIZE);
    memcpy(buf, sb, sizeof(*sb));
    pwrite(fd, buf, BSIZE, 0);
}

static void writeblock(int fd, int blk, const char *data) {
    pwrite(fd, data, BSIZE, blk * BSIZE);
}

int main(int argc, char *argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <image> <nblocks>\n", argv[0]);
        return 1;
    }
    const char *fname  = argv[1];
    uint32_t nblocks = atoi(argv[2]);
    if (nblocks < 100) nblocks = 100;

    // Create empty image
    int fd = open(fname, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { perror("open"); return 1; }
    ftruncate(fd, nblocks * BSIZE);

    uint32_t ninodes    = 200;
    uint32_t bmapblks   = (nblocks + BPB - 1) / BPB;
    uint32_t bmapstart  = 1;
    uint32_t inodestart = 1 + bmapblks;
    uint32_t datastart  = inodestart + (ninodes + IPB - 1) / IPB;

    // Write superblock
    struct xv6fs_superblock sb;
    memset(&sb, 0, sizeof(sb));
    sb.magic      = XV6FS_MAGIC;
    sb.size       = nblocks;
    sb.ninodes    = ninodes;
    sb.inodestart = inodestart;
    sb.bmapstart  = bmapstart;
    sb.datastart  = datastart;
    writesb(fd, &sb);

    // Init bitmap blocks (all free)
    char zero[BSIZE];
    memset(zero, 0, BSIZE);
    for (int i = 0; i < bmapblks; i++)
        writeblock(fd, bmapstart + i, zero);

    // Mark data blocks before datastart as used in bitmap
    uint32_t meta_end = datastart;
    for (uint32_t b = 0; b < meta_end; b++) {
        int idx = b / BPB;
        int bit = b % BPB;
        char buf[BSIZE];
        pread(fd, buf, BSIZE, (bmapstart + idx) * BSIZE);
        buf[bit / 8] |= (1 << (bit % 8));
        pwrite(fd, buf, BSIZE, (bmapstart + idx) * BSIZE);
    }

    // Init inodes
    char ibuf[BSIZE];
    memset(ibuf, 0, BSIZE);
    for (uint32_t i = 0; i < ninodes; i++) {
        int blk = sb.inodestart + i / IPB;
        int off = (i % IPB) * sizeof(struct xv6fs_dinode);
        pread(fd, ibuf, BSIZE, blk * BSIZE);
        // already zeroed (type = XV6FS_T_FREE)
        pwrite(fd, ibuf, BSIZE, blk * BSIZE);
    }

    // Create root inode
    struct xv6fs_dinode root;
    memset(&root, 0, sizeof(root));
    root.type  = XV6FS_T_DIR;
    root.nlink = 1;
    root.size  = 0;

    pread(fd, ibuf, BSIZE, sb.inodestart * BSIZE);
    memcpy(ibuf + ((XV6FS_ROOT_INO - 1) % IPB) * sizeof(struct xv6fs_dinode),
           &root, sizeof(root));
    pwrite(fd, ibuf, BSIZE, sb.inodestart * BSIZE);

    close(fd);
    printf("Created %s: %u blocks, %u inodes, data start @ %u\n",
           fname, nblocks, ninodes, datastart);
    return 0;
}
