#include "fs/vfs/fs.h"

#include "types.h"
#include "platform.h"
#include "param.h"
#include "defs.h"
#include "fs/vfs_ext4_ext.h"
#include "fs/vfs_fat_ext.h"
#include "fs/vfs/ops.h"
#include "proc/proc.h"

/*
 * mount table — supports multiple instances of the same fs type.
 * Slots are allocated in order; a slot with active==0 is free.
 */

struct mount_entry mount_table[NMOUNT];
filesystem_op_t *fs_ops_table[FS_TYPE_COUNT] = {
    NULL,        /* FS_NONE */
    &fat32_fs_op, /* FAT32 */
    &ext4_fs_op, /* EXT4   */
    NULL,        /* XV6FS  — not yet */
};

filesystem_t ext4_fs;
struct spinlock mount_table_lock;

/* ----------------------------------------------------------------
 *  init
 * ---------------------------------------------------------------- */

void init_fs_table(void)
{
    initlock(&mount_table_lock, "mount_table_lock");
    for (int i = 0; i < NMOUNT; i++) {
        mount_table[i].fs = NULL;
        mount_table[i].active = 0;
    }
    printf("init_fs_table finished\n");
}

void filesystem_init(void)
{
    /* register EXT4 as the root filesystem through the mount table */
    ext4_fs.dev           = ROOTDEV;
    ext4_fs.type          = EXT4;
    ext4_fs.mount_point   = "/";
    ext4_fs.mount_point_len = 1;
    ext4_fs.fs_op         = fs_ops_table[EXT4];
    ext4_fs.mount_flags   = 0;
    ext4_fs.fs_data       = NULL;
    ext4_fs.fs_dev        = NULL;

    int rc = fs_mount(&ext4_fs);
    if (rc != 0)
        panic("filesystem_init: mount root failed");

    /* set current-working-directory of the first process */
    struct proc *p = myproc();
    strcpy(p->cwd.path, "/");
    p->cwd.fs = vfs_lookup_fs("/");
}

/* ----------------------------------------------------------------
 *  mount / unmount
 * ---------------------------------------------------------------- */

int fs_mount(filesystem_t *fs)
{
    if (!fs || !fs->fs_op || !fs->mount_point)
        return -1;

    /* call backend mount outside the mount-table lock */
    if (fs->fs_op->mount) {
        int ret = fs->fs_op->mount(fs, 0, NULL);
        if (ret != 0) {
            printf("fs_mount: backend mount failed: %d\n", ret);
            return ret;
        }
    }

    acquire(&mount_table_lock);
    /* find a free slot */
    int slot = -1;
    for (int i = 0; i < NMOUNT; i++) {
        if (!mount_table[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        release(&mount_table_lock);
        printf("fs_mount: no free mount slots\n");
        if (fs->fs_op->umount)
            fs->fs_op->umount(fs);
        return -1;
    }

    mount_table[slot].fs = fs;
    mount_table[slot].active = 1;
    fs->ref = 1;  // held by the mount table entry itself
    release(&mount_table_lock);

    printf("fs_mount: %s at slot %d\n", fs->mount_point, slot);
    return 0;
}

int fs_umount(filesystem_t *fs)
{
    if (!fs)
        return -1;

    acquire(&mount_table_lock);

    /* find the slot for this filesystem */
    int slot = -1;
    for (int i = 0; i < NMOUNT; i++) {
        if (mount_table[i].active && mount_table[i].fs == fs) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        release(&mount_table_lock);
        return -1;
    }

    /*
     * ref includes the mount table reference plus any temporary lookup
     * reference held by the caller. More than that means some cwd/open file
     * or in-flight operation still points at this filesystem.
     */
    if (fs->ref > 2) {
        release(&mount_table_lock);
        return -1;
    }

    mount_table[slot].fs = NULL;
    mount_table[slot].active = 0;
    /* the mount table no longer holds a reference */
    if (fs->ref > 0)
        fs->ref--;
    release(&mount_table_lock);

    /* call backend umount after the filesystem is no longer discoverable */
    if (fs->fs_op && fs->fs_op->umount)
        fs->fs_op->umount(fs);

    printf("fs_umount: %s from slot %d\n", fs->mount_point, slot);
    return 0;
}

/* ----------------------------------------------------------------
 *  filesystem lookup
 * ---------------------------------------------------------------- */

filesystem_t *get_fs_by_type(fs_t type)
{
    acquire(&mount_table_lock);
    for (int i = 0; i < NMOUNT; i++) {
        if (mount_table[i].active && mount_table[i].fs->type == type) {
            filesystem_t *fs = mount_table[i].fs;
            fs->ref++;
            release(&mount_table_lock);
            return fs;
        }
    }
    release(&mount_table_lock);
    return NULL;
}

filesystem_t *get_fs_by_mount_point(const char *mp)
{
    acquire(&mount_table_lock);
    for (int i = 0; i < NMOUNT; i++) {
        filesystem_t *fs = mount_table[i].fs;
        if (mount_table[i].active && fs->mount_point &&
            !strcmp(fs->mount_point, mp)) {
            fs->ref++;
            release(&mount_table_lock);
            return fs;
        }
    }
    release(&mount_table_lock);
    return NULL;
}

/*
 * vfs_path_has_prefix — does `path` start with `prefix` at a
 * path-component boundary?
 *
 *   /mnt/fat     pref /mnt/fat   →  1   (exact)
 *   /mnt/fat/    pref /mnt/fat   →  1   (trailing /)
 *   /mnt/fat/a   pref /mnt/fat   →  1   (child)
 *   /mnt/fat2    pref /mnt/fat   →  0   (not a child — prefix ends mid-component)
 */
int vfs_path_has_prefix(const char *path, const char *prefix)
{
    if (!path || !prefix)
        return 0;
    if (strcmp(prefix, "/") == 0)
        return path[0] == '/';

    while (*prefix) {
        if (*path != *prefix)
            return 0;
        path++;
        prefix++;
    }
    /* prefix exhausted — path must be at end or at a '/' */
    return (*path == '\0' || *path == '/');
}

/*
 * vfs_lookup_fs — longest-prefix match across all mounted
 * filesystems.  Returns the filesystem whose mount point is the
 * longest prefix of `path`, respecting path-component boundaries.
 *
 * Falls back to the root filesystem if no better match is found.
 */
filesystem_t *vfs_lookup_fs(const char *path)
{
    filesystem_t *best = NULL;
    int best_len = 0;

    acquire(&mount_table_lock);
    for (int i = 0; i < NMOUNT; i++) {
        if (!mount_table[i].active)
            continue;
        filesystem_t *fs = mount_table[i].fs;
        if (!fs || !fs->mount_point)
            continue;

        int len = fs->mount_point_len;
        if (vfs_path_has_prefix(path, fs->mount_point) && len > best_len) {
            best = fs;
            best_len = len;
        }
    }
    if (best)
        best->ref++;
    release(&mount_table_lock);

    return best;
}

void vfs_put_fs(filesystem_t *fs)
{
    if (!fs) return;
    acquire(&mount_table_lock);
    if (fs->ref > 0)
        fs->ref--;
    release(&mount_table_lock);
}

void vfs_hold_fs(filesystem_t *fs)
{
    if (!fs) return;
    acquire(&mount_table_lock);
    fs->ref++;
    release(&mount_table_lock);
}

const char *vfs_path_to_fs(filesystem_t *fs, const char *path, char *buf)
{
    if (!fs || !path || !buf)
        return path;

    if (!fs->mount_point || strcmp(fs->mount_point, "/") == 0) {
        strncpy(buf, path, MAXPATH - 1);
        buf[MAXPATH - 1] = '\0';
        return buf;
    }

    int len = fs->mount_point_len;
    if (!vfs_path_has_prefix(path, fs->mount_point)) {
        strncpy(buf, path, MAXPATH - 1);
        buf[MAXPATH - 1] = '\0';
        return buf;
    }

    const char *sub = path + len;
    if (*sub == '\0') {
        strncpy(buf, "/", MAXPATH - 1);
    } else {
        strncpy(buf, sub, MAXPATH - 1);
    }
    buf[MAXPATH - 1] = '\0';
    return buf;
}
