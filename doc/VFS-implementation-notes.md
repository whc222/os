# SpringOS VFS Implementation Notes

## Goals

- Separate syscall code from concrete filesystem implementations.
- Support multiple filesystem backends through a shared operation table.
- Make path lookup mount-point aware and component safe.
- Keep backend-visible paths local to the mounted filesystem.

## Core Rules

1. Syscall code must not call ext4/fat32/xv6fs functions directly.
2. Path-based operations must first normalize the user path.
3. VFS resolves the owning filesystem by longest-prefix mount lookup.
4. Backend ops receive paths relative to the mount point.
5. Cross-filesystem `link` and `rename` must fail.
6. Unsupported backend operations are represented by NULL function pointers.

## Data Model

- `fs_t` identifies the backend family.
- `filesystem_t` describes one mounted instance.
- `filesystem_op` is the per-backend vtable.
- `mount_point` is the VFS-visible namespace root.

## Path Semantics

Example:

- mount point: `/`
- VFS path: `/a/b`
- backend path: `/a/b`

Example:

- mount point: `/mnt/fat`
- VFS path: `/mnt/fat/a/b`
- backend path: `/a/b`

## Compatibility Notes

- The current tree still uses ext4 as the root backend.
- ext4-specific allocators remain in the legacy ext4 adapter path.
- FAT32 and XV6FS should be added as independent backend adapters.

## Required Follow-up

- Replace the current type-indexed mount table with a real mount-instance table if multiple mounts of the same backend are needed.
- Move ext4-private object pools out of the generic VFS layer.
- Ensure all filesystem syscalls go through `kernel/fs/vfs/vfs.c`.
