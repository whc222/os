#include "types.h"
#include "param.h"
#include "platform.h"
#include "defs.h"
#include "lock/lock.h"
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
        itable.inode[i].i_op = NULL;  // set by filesystem backend on allocation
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
    acquire(&itable.lock);
    inode->i_valid = 0;
    release(&itable.lock);
    return inode;
}
