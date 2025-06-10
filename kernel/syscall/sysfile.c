//
// File-system system calls.
// Mostly argument checking, since we don't trust
// user code, and calls into file.c and fs.c.
//

#include <fs/vfs/ops.h>

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "fs/stat.h"
#include "lock/lock.h"
#include "proc/proc.h"
#include "fs/fcntl.h"
#include "fs/vfs/file.h"
#include "fs/vfs/inode.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/ops.h"
#include "fs/vfs_ext4_ext.h"
int execve(char *path, char **argv, char **envp);

// Fetch the nth word-sized system call argument as a file descriptor
// and return both the descriptor and the corresponding struct file.
static int
argfd(int n, int *pfd, struct file **pf)
{
  int fd;
  struct file *f;

  argint(n, &fd);
  if(fd < 0 || fd >= NOFILE || (f=myproc()->ofile[fd]) == 0)
    return -1;
  if(pfd)
    *pfd = fd;
  if(pf)
    *pf = f;
  return 0;
}

// Allocate toa file descripr for the given file.
// Takes over file reference from caller on success.
static int
fdalloc(struct file *f)
{
  int fd;
  struct proc *p = myproc();

  for(fd = 0; fd < NOFILE; fd++){
    if(p->ofile[fd] == 0){
      p->ofile[fd] = f;
      return fd;
    }
  }
  return -1;
}

uint64
sys_dup(void)
{
  struct file *f;
  int fd;

  if(argfd(0, 0, &f) < 0)
    return -1;
  if((fd=fdalloc(f)) < 0)
    return -1;
  get_fops()->dup(f);
  return fd;
}

uint64
sys_read(void)
{
  struct file *f;
  int n;
  uint64 p;

  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return get_fops()->read(f, p, n);
}

uint64
sys_write(void)
{
  struct file *f;
  int n;
  uint64 p;
  
  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;

  return get_fops()->write(f, p, n);
}

uint64
sys_close(void)
{
  int fd;
  struct file *f;

  if(argfd(0, &fd, &f) < 0)
    return -1;
  myproc()->ofile[fd] = 0;
  get_fops()->close(f);
  return 0;
}

uint64
sys_fstat(void)
{
  struct file *f;
  uint64 st; // user pointer to struct stat

  argaddr(1, &st);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return get_fops()->fstat(f, st);
}

// Create the path new as a link to the same inode as old.
uint64
sys_linkat(void)
{
  char newpath[MAXPATH], oldpath[MAXPATH];
  int olddirfd, newdirfd, flags;

  if (argstr(1, oldpath, MAXPATH) < 0 || argstr(3, newpath, MAXPATH) < 0) {
    return -1;
  }
  argint(0, &olddirfd);
  argint(2, &newdirfd);
  argint(4, &flags);

  struct filesystem *fs = get_fs_from_path(oldpath);
  if (fs == NULL) {
    return -1;
  }
  if (fs->type == EXT4) {
    const char *old_path = olddirfd == AT_FDCWD ? myproc()->cwd.path : myproc()->ofile[olddirfd]->f_path;
    const char *new_path = newdirfd == AT_FDCWD ? myproc()->cwd.path : myproc()->ofile[newdirfd]->f_path;
    char oldpath_abs[MAXPATH] = {0};
    char newpath_abs[MAXPATH] = {0};
    get_absolute_path(oldpath, old_path, oldpath_abs);
    get_absolute_path(newpath, new_path, newpath_abs);
    if (vfs_ext_link(oldpath_abs, newpath_abs) < 0) {
      return -1;
    }
  }
  return 0;
}

//只查找被某个进程打开的文件
static struct file *find_file(const char *path) {
  extern struct proc proc[NPROC];
  struct proc *p;
  for (int i = 0; i < NPROC; i++) {
    p = &proc[i];
    for (int j = 0; j < NOFILE; j++) {
      if (p->ofile[j] && p->ofile[j]->f_count > 0  &&
          !strcmp(p->ofile[j]->f_path, path)) {
            return p->ofile[j];
          }
    }
  }
  return NULL;
}

uint64
sys_unlinkat(void)
{
  char path[MAXPATH];
  int dirfd, flags;
  // uint off;
  argint(0, &dirfd);
  argint(2, &flags);
  if (argstr(1, path, MAXPATH) < 0)
    return -1;

  struct filesystem *fs = get_fs_from_path(path);
  if (fs == NULL) {
    return -1;
  }

  if (fs->type == EXT4) {
    const char *dirpath = dirfd == AT_FDCWD ? myproc()->cwd.path : myproc()->ofile[dirfd]->f_path;
    char absolute_path[MAXPATH]={0};
    get_absolute_path(path, dirpath, absolute_path);
    struct file *f = find_file(absolute_path);
    if (f) {
      f->removed = 1;
    } else if (vfs_ext_rm(absolute_path) < 0) {
      return -1;
    }
  }
  return 0;
}

/*
 *检查文件是否存在
 *不存在则创建
*/
// static struct inode*
// create(int dirfd, char *path, short type, short major, short minor)
// {
//   struct inode *ip, *dp;
//   char name[MAXPATH]={0};

//   if((dp = find_inode(path, dirfd, name)) == 0)
//    return 0;

//   if (dp->i_op == 0) {
//     panic("create: no i_op");
//   }

//   dp->i_op->lock(dp);

//   if ((ip = find_inode(path, dirfd, name)) != 0) {
//     dp->i_op->unlock(ip);
//     return 0;
//   }

//   ip = dp->i_op->create(dp, name, type, major, minor);
//   return ip;
// }

uint64 sys_mknod(void) {
  char path[MAXPATH];
  int major, minor;

  argint(1, &major);
  argint(2, &minor);

  if (argstr(0, path, MAXPATH) < 0) {
    return -1;
  }

  struct filesystem *fs = get_fs_from_path(path);
  if (fs == NULL) {
    return -1;
  }

  if (fs->type == EXT4) {
    char absolute_path[MAXPATH] = {0};
    get_absolute_path(path, myproc()->cwd.path, absolute_path);
    uint32 dev = major;
    if (vfs_ext_mknod(absolute_path, T_CHR, dev) < 0) {
      return -1;
    }
  }
  return -1;
}

uint64
sys_openat(void)
{
  char path[MAXPATH];
  int omode, flags, dirfd;
  struct file *f;
  // int n;

  argint(0, &dirfd);
  if(argstr(1, path, MAXPATH) < 0)
    return -1;
  argint(2, &flags);
  argint(3, &omode);


  struct filesystem *fs = get_fs_from_path(path);
  if (fs->type == FAT32) {
      /*
       *未实现
       */
  } else if (fs->type == EXT4) {
    const char *dirpath = AT_FDCWD ? myproc() -> cwd.path : myproc() -> ofile[dirfd]->f_path;
    char absolute_path[MAXPATH] = {0};
    get_absolute_path(path, dirpath, absolute_path);

    if ((f = filealloc()) == 0) {
      return -1;
    }
    int fd = -1;
    if ((fd = fdalloc(f)) < 0) {
      printf("fdalloc failed\n");
      get_fops()->close(f);
      return -1;
    }
    f->f_flags = flags;
    f->f_mode = omode;
    f->f_count = 1;
    strcpy(f->f_path, absolute_path);
    if (vfs_ext_openat(f) < 0) {
      printf("vfs_ext_openat failed %s\n", f->f_path);
      get_fops()->close(f);
      myproc()->ofile[fd] = 0;
      return -1;
    }
    return fd;
  }
  return -1;
}

uint64
sys_mkdirat(void)
{
  char path[MAXPATH];
  int dirfd;
  // struct inode *ip;
  int o_mode;
  argint(0, &dirfd);
  argint(2, (int *) &o_mode);

  if (argstr(1, path, MAXPATH) < 0) {
    return -1;
  }

  filesystem_t *fs = get_fs_from_path(path);
  if (fs == NULL) {
    return -1;
  }
  if (fs->type == EXT4) {
    const char *dirpath = AT_FDCWD ? myproc() -> cwd.path : myproc() -> ofile[dirfd]->f_path;
    char absolute_path[MAXPATH]={0};

    get_absolute_path(path, dirpath, absolute_path);
    if (vfs_ext_mkdir(absolute_path, o_mode) < 0) {
      return -1;
    }
  }

  return 0;
}

uint64
sys_chdir(void)
{
  char path[MAXPATH];
  // struct inode *ip;
  struct proc *p = myproc();

  filesystem_t *fs = get_fs_from_path(path);
  if (fs == NULL) {
    return -1;
  }
  if(argstr(0, path, MAXPATH) < 0){
    return -1;
  }
  char absolute_path[MAXPATH]={0};
  if (fs->type == EXT4) {
    get_absolute_path(path, p->cwd.path, absolute_path);
    if (vfs_ext_is_dir(absolute_path) != EOK) {
      return -1;
    }
  }
  strncpy(p->cwd.path, absolute_path, MAXPATH);
  return 0;
}


/*
 *TODO：使用动态内存分配
 */
uint64
sys_execve(void)
{
  char path[MAXPATH], *argv[MAXARG], *envp[MAXENV];
  int i;
  uint64 uargv, uarg, uenvp, uenv;

  argaddr(1, &uargv);
  argaddr(2, &uenvp);
  if(argstr(0, path, MAXPATH) < 0) {
    return -1;
  }
  memset(argv, 0, sizeof(argv));
  for(i=0;; i++){
    if(i >= NELEM(argv)){
      goto bad;
    }
    if(fetchaddr(uargv+sizeof(uint64)*i, (uint64*)&uarg) < 0){
      goto bad;
    }
    if(uarg == 0){
      argv[i] = 0;
      break;
    }
    argv[i] = kalloc(); //TODO
    if(argv[i] == 0)
      goto bad;
    if(fetchstr(uarg, argv[i], PGSIZE) < 0)
      goto bad;
  }

  if (uenvp) {
    printf("Here %ld\n", uenvp);
    memset(envp, 0, sizeof(envp));
    for(i=0;; i++){
      if(i >= NELEM(envp)){
        goto bad;
      }
      if(fetchaddr(uenvp+sizeof(uint64)*i, (uint64*)&uenv) < 0){
        goto bad;
      }
      if(uenv == 0){
        envp[i] = 0;
        break;
      }
      envp[i] = kalloc();
      if(envp[i] == 0)
        goto bad;
      if(fetchstr(uenv, envp[i], PGSIZE) < 0)
        goto bad;
    }
  } else {
    envp[0] = 0;
  }

  int ret = execve(path, argv, envp);

  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);
  if (uenvp) {
    for(i = 0; i < NELEM(envp) && envp[i] != 0; i++)
    kfree(envp[i]);
  }

  return ret;

 bad:
  printf("sys_execve failed\n");
  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);
  for(i = 0; i < NELEM(envp) && envp[i] != 0; i++)
    kfree(envp[i]);
  return -1;
}

uint64 sys_exec(void) {
  myproc()->trapframe->a2 = 0;
  return sys_execve();
}


uint64
sys_pipe2(void)
{
  uint64 fdarray; // user pointer to array of two integers
  struct file *rf, *wf;
  int fd0, fd1;
  struct proc *p = myproc();

  argaddr(0, &fdarray);
  if(pipealloc(&rf, &wf) < 0)
    return -1;
  fd0 = -1;
  if((fd0 = fdalloc(rf)) < 0 || (fd1 = fdalloc(wf)) < 0){
    if(fd0 >= 0)
      p->ofile[fd0] = 0;
    get_fops()->close(rf);
    get_fops()->close(wf);
    return -1;
  }
  if(copyout(p->pagetable, fdarray, (char*)&fd0, sizeof(fd0)) < 0 ||
     copyout(p->pagetable, fdarray+sizeof(fd0), (char *)&fd1, sizeof(fd1)) < 0){
    p->ofile[fd0] = 0;
    p->ofile[fd1] = 0;
    get_fops()->close(rf);
    get_fops()->close(wf);
    return -1;
  }
  return 0;
}


uint64 sys_getcwd(void) {
  uint64 buf;
  int size;
  argint(1, &size);
  argaddr(0, &buf);

  char path[MAXPATH];
  strncpy(path, myproc()->cwd.path, MAXPATH);
  if (copyout(myproc()->pagetable, buf, path, strlen(path) + 1) < 0) {
    return 0;
  }
  return buf;
}

uint64 sys_dup3(void) {
  int old, new;
  argint(0, &old);
  argint(1, &new);
  struct proc *p = myproc();

  if (old == new) {
    return old;
  }

  if (p->ofile[old] == 0) {
    printf("sys_dup3 failed %d not exist\n", old);
    return -1;
  }

  if (p->ofile[new] != 0) {
    printf("sys_dup3 failed %d already exist\n", new);
    return -1;
  }
  p->ofile[new] = p->ofile[old];
  get_fops()->dup(p->ofile[old]);

  return new;
}

// uint64 sys_getdents64(void) {
//   struct file *f;
//   uint64 buf;
//   int len;
//   argfd(0, 0, &f);
//   argaddr(1, &buf);
//   argint(2, &len);

//   struct linux_dirent64 *d = kalloc();
//   if (d == NULL) {
//     return -1;
//   }
//   uint64 nread = 0;
//   if ((nread = vfs_ext_getdents(f, d, len)) < 0) {
//     kfree(d);
//     return -1;
//   }
//   len = MIN(len, nread);
//   if (copyout(myproc()->pagetable, buf, (char*)d, len) < 0) {
//     kfree(d);
//     return -1;
//   }
//   kfree(d);
//   return 0;
// }

uint64
sys_getdents64(void) {
  struct file *f;
  uint64 buf; // 这是用户空间的 buffer 地址
  int len;    // 这是用户期望读取的最大长度

  // 1. 获取参数
  argfd(0, 0, &f);
  argaddr(1, &buf);
  argint(2, &len);
  
  // -- 添加日志 --
  // printf("[KERNEL] sys_getdents64: ENTERED. user_buf=0x%ld, user_len=%d\n", buf, len);

  // 2. 在内核中分配一个临时缓冲区
  //    注意：这里应该分配一个和用户缓冲区一样大的空间，而不是只分配一个 dirent 结构体的大小。
  //    因为 vfs_ext_getdents 需要空间来填充多个目录项。
  char *kbuf = kalloc(); // kalloc() 分配一页 (PGSIZE)，通常是 4096 字节。
  if (kbuf == NULL) {
    // printf("[KERNEL] sys_getdents64: kalloc failed!\n");
    return -1;
  }
  
  // 3. 调用 VFS/文件系统层来填充内核缓冲区
  int nread = 0; // 实际从文件系统读取到的字节数
  if ((nread = vfs_ext_getdents(f, (struct linux_dirent64 *)kbuf, PGSIZE)) < 0) { // 使用 PGSIZE 作为内核缓冲区的长度
    // printf("[KERNEL] sys_getdents64: vfs_ext_getdents returned error %d\n", nread);
    kfree(kbuf);
    return -1;
  }

  // -- 添加日志 --
  // printf("[KERNEL] sys_getdents64: vfs_ext_getdents returned %d bytes.\n", nread);
  
  if (nread == 0) { // 如果底层返回0，说明真的读完了
    kfree(kbuf);
    return 0;
  }
  
  // 4. 决定要复制多少字节到用户空间
  //    不能超过用户请求的长度 len，也不能超过实际读到的长度 nread
  int bytes_to_copy = MIN(len, nread);
  
  // 5. 将内核缓冲区的数据复制到用户空间
  if (copyout(myproc()->pagetable, buf, kbuf, bytes_to_copy) < 0) {
    // printf("[KERNEL] sys_getdents64: copyout failed!\n");
    kfree(kbuf);
    return -1;
  }

  // 6. 释放内核缓冲区
  kfree(kbuf);
  
  // -- 添加日志 --
  //printf("[KERNEL] sys_getdents64: EXITING. Returning %d to user.\n", bytes_to_copy);

  // 7. 【关键修复】返回实际复制到用户空间的字节数！
  return bytes_to_copy;
}

uint64 sys_mount(void) {
  return 0;
}

uint64 sys_umount2(void) {
  return 0;
}



