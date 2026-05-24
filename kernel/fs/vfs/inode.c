#include "types.h"
#include "param.h"
#include "hal/arch.h"
#include "defs.h"
#include "lock/lock.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/inode.h"

struct {
    struct spinlock lock;
    struct inode inode[NINODE];
} itable;

void inodeinit() {
    int i = 0;

    initlock(&itable.lock, "itable");
    for (i = 0; i < NINODE; i++) {
        initlock(&itable.inode[i].lock, "inode");
        itable.inode[i].i_op = NULL;
        itable.inode[i].i_fs = NULL;
        itable.inode[i].i_valid = 0;
    }
    printf("inodeinit: NINODE=%d, all i_valid=0\n", NINODE);
}

struct inode *get_inode() {
    int i;
    acquire(&itable.lock);
    for (i = 0; i < NINODE; i++) {
        if (itable.inode[i].i_valid == 0) {
            itable.inode[i].i_valid = 1;
            itable.inode[i].i_fs = NULL;
            break;
        }
    }
    release(&itable.lock);
    if (i == NINODE) {
        printf("get_inode: no free inode (NINODE=%d)\n", NINODE);
        return NULL;
    }
    return &itable.inode[i];
}
struct inode *free_inode(struct inode *inode) {
    if (!inode) return NULL;
    if (inode->i_fs) {
        vfs_put_fs(inode->i_fs);
        inode->i_fs = NULL;
    }
    acquire(&itable.lock);
    /* clear only business fields; preserve lock state */
    inode->i_dev   = 0;
    inode->i_mode  = 0;
    inode->i_type  = 0;
    inode->i_ino   = 0;
    inode->i_valid = 0;
    inode->i_count = 0;
    inode->i_nlink = 0;
    inode->i_uid   = 0;
    inode->i_gid   = 0;
    inode->i_rdev  = 0;
    inode->i_size  = 0;
    inode->i_atime = 0;
    inode->i_mtime = 0;
    inode->i_ctime = 0;
    inode->i_blocks  = 0;
    inode->i_blksize = 0;
    inode->i_op      = NULL;
    inode->i_sb      = NULL;
    memset(&inode->i_info, 0, sizeof(inode->i_info));
    release(&itable.lock);
    return inode;
}
