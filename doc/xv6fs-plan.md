# xv6 文件系统实现方案

## 一、设计目标

在 SpringOS 的 VFS 框架下新增 xv6 文件系统后端，使系统支持 ext4、FAT32、xv6fs 三种文件系统共存，并继续验证 VFS 的通用性。

实现策略采用分阶段交付，不一次性完成全部操作。第一版优先保证 mount、路径解析、只读访问和基本 CRUD 稳定；后续再补 link、mknod、权限/时间等扩展语义。

## 二、磁盘布局

xv6 使用 512 字节块（与 SpringOS BSIZE 一致），磁盘布局如下：

```
┌────────┬──────────┬──────────┬───────────┬───────────────┬──────────────┐
│ blk 0  │  blk 1   │ blk 2-31 │ inode区   │   位图区      │   数据块区    │
│ boot   │ 超级块   │ 日志(30) │ inodes    │  block bitmap │  data blocks  │
│(未使用) │          │  (预留)   │           │               │              │
└────────┴──────────┴──────────┴───────────┴───────────────┴──────────────┘
```

超级块位置：块 1
根目录 inode 号：1（inode 0 保留为"空闲"）

## 三、新增文件

| 文件 | 行数估算 | 用途 |
|------|----------|------|
| `include/fs/vfs_xv6_ext.h` | ~10 | 暴露 `xv6_fs_op` 外部符号 |
| `include/fs/vfs_xv6_blockdev_ext.h` | ~15 | xv6 块设备适配器头文件 |
| `kernel/fs/VFS_xv6_block.c` | ~60 | 块设备：封装 bread/bwrite/bget |
| `kernel/fs/VFS_xv6.c` | ~900 | **主后端**：分阶段实现 filesystem_op |
| `tools/mkxv6fs.c` | ~250 | mkfs 工具：创建空 xv6 镜像 |

## 四、修改文件

| 文件 | 变更 |
|------|------|
| `kernel/fs/vfs/fs.c` | `fs_ops_table[XV6FS] = &xv6_fs_op` |
| `Makefile` | 添加 `xv6.img` 目标、mkfs 构建、QEMU 第三磁盘 |

## 五、核心数据结构（内存）

```c
// 每文件系统运行时状态
struct xv6_fs {
    struct vfs_xv6_blockdev *bdev;  // 块设备
    int own_bdev;
    struct xv6_superblock sb;       // 超级块缓存
    uint32 *free_map;               // 可选：空闲块位图缓存 (kmalloc)
    uint32 free_map_blocks;         // 位图占用块数
    struct spinlock lock;
};

// 每个打开文件的状态（类比 FAT32 的 fat_file）
struct xv6_file {
    uint32 inum;
    struct xv6_dinode inode;   // 缓存的 dinode (含 13 个块指针)
    uint32 off;                // 文件偏移（由 f_pos 驱动，此处只缓存块号）
    struct xv6_fs *fs;
};

// inode 私有数据（塞入 i_info[512]）
struct xv6_inode_data {
    struct xv6_fs *fs;
    uint32 inum;
    struct xv6_dinode dinode;
};
```

第一版可以不缓存完整 `free_map`，直接读写 bitmap block，降低一致性风险。等 CRUD 稳定后再加入位图缓存和 `flush` 写回策略。

## 六、核心数据结构（磁盘，小端）

```c
// 超级块 — 占一个扇区（块 1）
struct xv6_superblock {
    uint32 magic;        // xv6fs 魔数，用于 mount 识别
    uint32 size;         // 文件系统总块数
    uint32 nblocks;      // 数据块数量
    uint32 ninodes;      // inode 总数
    uint32 nlog;         // 日志块数（本实现预留，不使用）
    uint32 logstart;     // 日志起始块
    uint32 inodestart;   // inode 区域起始块
    uint32 bmapstart;    // 位图区域起始块
};

// 磁盘 inode — 64 字节
#define XV6_NDIRECT  12
#define XV6_NINDIRECT (BSIZE / 4)   // 128

struct xv6_dinode {
    uint16 type;                        // 0=free, 1=file, 2=dir, 3=device
    uint16 major;
    uint16 minor;
    uint16 nlink;
    uint32 size;                        // 文件大小（字节）
    uint32 addrs[XV6_NDIRECT + 1];      // 12 直接 + 1 间接指针
};

// 目录项 — 16 字节
#define XV6_DIRSIZ 14
struct xv6_dirent {
    uint16 inum;
    char   name[XV6_DIRSIZ];
};

// 常量
#define XV6_MAGIC      0x10203040
#define XV6_IPB        (BSIZE / 64)     // 每块 inode 数 = 8
#define XV6_BPB        (BSIZE * 8)      // 每个位图块的比特数 = 4096
#define XV6_ROOT_INO   1
#define XV6_MAX_FILE   (XV6_NDIRECT + XV6_NINDIRECT)  // 最大文件块数 = 140 (70KB)
```

原版 xv6 `dinode` 不包含 `mode/uid/gid/atime/mtime/ctime`。因此第一版 `chmod/chown/utimens` 不做真实持久化语义：

- `chmod`：可以先返回 `0` 或仅在内存态模拟；若需要持久化，必须扩展磁盘 inode 格式。
- `chown`：教学场景可返回 `-ENOTSUP` 或 no-op。
- `utimens`：可返回 `0`，但不保证重启后保留。

如果后续要做真实权限和时间戳，另起 `xv6fs v2` 磁盘格式，不要混入第一版。

## 七、逐函数实现说明

### 7.1 块设备层（`VFS_xv6_block.c`）

```c
struct vfs_xv6_blockdev { int dev; };
// vfs_xv6_blockdev_create(int dev)
// vfs_xv6_blockdev_destroy(bdev)
// xv6_block_read(bdev, buf, block, count)    — 调 bread
// xv6_block_write(bdev, buf, block, count)   — 调 bget+bwrite
```

块号直接映射到磁盘扇区，无分区偏移（与 FAT32 不同，xv6 镜像即整个磁盘）。

### 7.2 挂载（mount）

1. 读取块 1（超级块），校验 `sb.magic`
2. 分配 `xv6_fs`，缓存超级块参数
3. 第一版不强制缓存空闲块位图；写路径直接读写 bitmap block
4. 初始化锁

`mkxv6fs` 必须写入 magic，避免 mount 到错误镜像时被误识别。

### 7.3 块分配 / 释放

```c
// 从位图中找第一个 0 比特，置 1，写回对应 bitmap block
balloc(xv6_fs) → block number 或 0

// 将位图对应比特清零，写回对应 bitmap block
bfree(xv6_fs, block number)
```

### 7.4 inode 读写

```c
// 根据 inode 号读取 dinode
read_dinode(xv6_fs, inum, dinode*)
// 块号 = sb.inodestart + inum / IPB
// 偏移 = (inum % IPB) * 64

// 回写 dinode
write_dinode(xv6_fs, inum, dinode*)
```

### 7.5 目录操作

```c
// 在目录 inode 中搜索 name，返回 inode 号
dirlookup(xv6_fs, dinode*, name) → inum 或 0

// 向目录 inode 末尾追加一个新条目
dirlink(xv6_fs, dinode*, name, inum)

// 将目录中 inum 匹配的条目标记为空闲（inum=0）
dirunlink(xv6_fs, dinode*, name)
```

目录遍历：逐块读取，每 16 字节一个 `xv6_dirent`，`inum == 0` 为空闲槽。

### 7.6 路径解析（namei）

从根 inode (inum=1) 或当前 inode 出发，逐级 `dirlookup`。

```c
xv6_namei(xv6_fs, path) → dinode + inum  // 在锁内完成
```

### 7.7 文件读写

```
文件偏移 → 逻辑块号 = offset / BSIZE
逻辑块号 < 12     → 直接块 → addrs[n]
逻辑块号 >= 12    → 间接块 → addrs[12] 指向的一整块中的第 (n-12) 个 uint32
```

读（`xv6_read`）：根据偏移走块映射，bread 数据块，either_copyout  
写（`xv6_write`）：偏移超过当前大小时分配新块，bget+bwrite+brelse，更新 size

### 7.8 `filesystem_op` 映射

| 操作 | 第一版策略 | 说明 |
|------|------|------|
| mount / umount | xv6_mount / xv6_umount | 读写超级块+位图 |
| statfs | xv6_statfs | 报告块数/inode数/空闲 |
| flush | xv6_flush | 第一版可 no-op；有位图缓存后写回脏位图 |
| open / close | xv6_open / xv6_close | 分配/释放 xv6_file |
| read / write | xv6_read / xv6_write | 直接+间接块映射 |
| readat / writeat | xv6_readat / xv6_writeat | 保存/恢复 f_pos |
| getdents | xv6_getdents | 转 xv6_dirent → linux_dirent64 |
| lseek / truncate | xv6_lseek / xv6_truncate | 偏移校验+截断释放块 |
| stat / fstat | xv6_stat / xv6_fstat | dinode → kstat 映射 |
| mkdir | xv6_mkdir | 分配 inode + "."/".." |
| unlink | xv6_unlink | dirunlink + nlink=0 时释放 |
| link | 第二阶段 xv6_link | nlink++ + dirlink |
| symlink | NULL | xv6fs 第一版不支持，VFS 返回 `-ENOTSUP` |
| readlink | NULL | 同上 |
| rename | xv6_rename | dirlink + dirunlink |
| chmod / chown | 后续兼容实现 | 原版 dinode 无权限/属主字段 |
| utimens | 后续兼容实现 | 原版 dinode 无时间字段 |
| mknod | 第二阶段 xv6_mknod | 创建设备 inode |
| is_dir | xv6_is_dir | 检查 dinode.type == T_DIR |
| namei | xv6_namei | 路径 → inode（含 inode_ops） |

### 7.9 inode_operations（execve 路径）

```c
xv6_i_lock      → acquire(&fs->lock)
xv6_i_unlock    → release(&fs->lock)
xv6_i_unlockput → unlock + free_inode(ip)
xv6_i_read      → 直接+间接块映射读取（与 xv6_read 共享逻辑）
```

## 八、mkfs 工具（`tools/mkxv6fs.c`）

一个在构建机上运行的 C 程序：

1. 创建指定大小的空文件（如 8MB）
2. 在块 1 写入超级块
3. 初始化 inode 区域：inode 0 清零，inode 1 标记为目录（type=T_DIR, nlink=1）
4. 初始化位图：标记超级块、inode 区、位图区、日志区、根目录块为已用
5. 分配根目录的第一个数据块，写入 "." 和 ".."

## 九、Makefile 集成

```makefile
XV6_IMG_SIZE_MB := 8

xv6.img: FORCE tools/mkxv6fs
    tools/mkxv6fs xv6.img $(XV6_IMG_SIZE_MB)

tools/mkxv6fs: tools/mkxv6fs.c
    gcc -o $@ $<

# QEMU sh 变体加第三块盘，注意 bus/slot 不能与现有 rootfs/fat32 冲突：
QEMUOPTS_SH_RV += -drive file=xv6.img,if=none,format=raw,id=x2
QEMUOPTS_SH_RV += -device virtio-blk-device,drive=x2,bus=virtio-mmio-bus.2
```

LoongArch 使用 virtio PCI 时增加第三个 `virtio-blk-pci` 设备即可。设备名约定为 `vda3`，但最终以当前块设备枚举逻辑为准。

## 十、测试方案

测试按实现阶段递增执行，不在第一版强行测试尚未实现的 hardlink、mknod、exec。

### 阶段 1-3：挂载和只读

```sh
# 启动后
mkdir /xv6
mount vda3 /xv6 xv6fs      # dev=3 → VIRTIO2

ls /xv6
stat /xv6
cat /xv6/README
umount /xv6
```

### 阶段 4-6：基本 CRUD、目录、rename

```sh
mkdir /xv6
mount vda3 /xv6 xv6fs

echo hello > /xv6/test.txt
cat /xv6/test.txt
stat /xv6/test.txt

mkdir /xv6/sub
echo world > /xv6/sub/file
cat /xv6/sub/file
rmdir /xv6/sub              # 应失败：非空目录
rm /xv6/sub/file
rmdir /xv6/sub

mv /xv6/test.txt /xv6/renamed.txt
cat /xv6/renamed.txt
rm /xv6/renamed.txt

umount /xv6
```

### 阶段 7 之后：hardlink、mknod、exec

```sh
mkdir /xv6
mount vda3 /xv6 xv6fs

echo link-test > /xv6/a
ln /xv6/a /xv6/hard
cat /xv6/hard
stat /xv6/a
stat /xv6/hard

mknod /xv6/console c 1 0

rm /xv6/hard
rm /xv6/a
umount /xv6
```

## 十一、分阶段实现顺序

| 阶段 | 内容 | 验证目标 |
|------|------|----------|
| 1 | `tools/mkxv6fs.c`、块设备层、VFS 注册、QEMU 第三盘 | 能生成 `xv6.img`，能识别 `xv6fs` 类型 |
| 2 | mount/umount/statfs、超级块校验、inode 读写、namei、is_dir、stat | `mount vda3 /xv6 xv6fs`、`stat /xv6` |
| 3 | open/close、read/readat、getdents、fstat、lseek，只读路径 | `ls /xv6`、`cat /xv6/README` |
| 4 | balloc/bfree、O_CREAT、write/writeat、truncate、unlink 文件 | `echo hello > /xv6/a`、`cat /xv6/a`、`rm /xv6/a` |
| 5 | mkdir、rmdir、目录非空检查、目录 getdents 完整性 | `mkdir /xv6/d`、非空 `rmdir` 失败、空目录删除成功 |
| 6 | rename，先同目录，后跨目录；覆盖目标按 POSIX 子集处理 | `mv /xv6/a /xv6/b`、跨目录 rename |
| 7 | hardlink、mknod | `ln /xv6/a /xv6/hard`，Links 计数正确 |
| 8 | inode_operations 支持 execve 路径 | 能从 xv6fs 中执行简单用户程序 |
| 9 | chmod/chown/utimens 兼容层或 xv6fs v2 扩展字段 | 明确 no-op/`-ENOTSUP` 或持久化语义 |

每个阶段都必须在 RISC-V 和 LoongArch 上完成固定回归测试后再进入下一阶段。第一版完成到阶段 6 即可认为 xv6fs 后端接入 VFS 成功。

## 十二、错误码要求

所有后端函数返回明确负 errno，不再返回粗略 `-1`：

| 场景 | 返回 |
|------|------|
| 路径不存在 | `-ENOENT` |
| 父路径不是目录 | `-ENOTDIR` |
| 目标是目录但按文件操作 | `-EISDIR` |
| 目录非空 | `-ENOTEMPTY` |
| 目标已存在 | `-EEXIST` |
| 空间不足 | `-ENOSPC` |
| 文件过大 | `-EFBIG` |
| 参数非法 | `-EINVAL` |
| 不支持操作 | `-ENOTSUP` |

## 十三、第一版不做的内容

- 不实现 symlink/readlink。
- 不实现日志事务，日志区只预留。
- 不保证 chmod/chown/utimens 持久化。
- 不替换 ext4 root，只作为可挂载文件系统。
- 不做崩溃一致性保证；rename 先按教学 OS 语义实现。
