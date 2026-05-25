# xv6fs 原生文件系统设计

## 目标

实现原始 xv6-riscv 文件系统作为 VFS 后端，通过 `filesystem_op` vtable 对接到现有 VFS 层。去掉日志层简化实现，保留完整的 inode/目录/分配器功能。

## 磁盘布局

```
Block 0:    Superblock (超级块)
Block 1:    Inode bitmap
Block 2:    Block bitmap
Block 3..:  Inode table (每 inode 64 字节)
后续块:     数据区
```

### 超级块结构
```c
struct xv6fs_superblock {
    uint32 magic;      // 0x58463600
    uint32 size;       // 总块数
    uint32 ninodes;    // inode 总数
    uint32 inodestart; // inode 表起始块号
    uint32 bmapstart;  // block bitmap 起始块号
    uint32 datastart;  // 数据区起始块号
};
```

### 目录项（16 字节）
```c
struct xv6fs_dirent {
    uint16 inum;
    char   name[14];
};
```

### On-disk Inode（64 字节）
```c
struct xv6fs_dinode {
    uint16 type;   // 0=free, 1=file, 2=dir, 3=device
    uint16 nlink;
    uint32 size;
    uint32 addrs[NDIRECT + NINDIRECT];
};
```

## VFS 集成

xv6fs 实现 `struct filesystem_op`，注册在 `fs_ops_table[XV6FS]`。

支持操作：mount, umount, statfs, open, close, read, write, readat, writeat, getdents, lseek, truncate, stat, fstat, mkdir, unlink, link, rename, mknod, is_dir, namei。

不支持操作：symlink, readlink, chmod, chown, utimens → 返回 -1。

### 内存结构
```c
struct xv6fs_inode {
    uint16 inum;
    struct xv6fs_dinode dinode;
    int valid;
};
```
文件打开时 `vnode.data` 指向 xv6fs_inode，`vnode.fs` 指向 xv6fs 的 filesystem_t。

## 文件清单

新建：
- `include/fs/xv6fs.h` — 超级块、目录项、inode 结构定义
- `kernel/fs/xv6fs.c` — 完整实现（~800 行）

修改：
- `kernel/fs/vfs/fs.c` — fs_ops_table[XV6FS] = &xv6fs_op
- `Makefile` — 无需修改（K_SRC_COMMON 自动覆盖）

## 核心函数

| 分类 | 函数 | 说明 |
|------|------|------|
| 分配 | xv6fs_balloc, xv6fs_bfree | 块分配/释放 |
| 分配 | xv6fs_ialloc, xv6fs_ifree | inode 分配/释放 |
| inode | xv6fs_read_inode, xv6fs_write_inode | 读写磁盘 inode |
| 映射 | xv6fs_bmap | 逻辑块号 → 物理块号 |
| 目录 | xv6fs_dirlookup, xv6fs_dirlink | 目录查找/添加 |
| VFS | xv6fs_mount, xv6fs_open, xv6fs_read, ... | VFS 接口实现 |
