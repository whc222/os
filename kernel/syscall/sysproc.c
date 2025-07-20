#include "types.h"
#include "platform.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include <lock/lock.h>
#include <proc/proc.h>
#include "lib/sbi.h"
#include "time.h"
#include "mem.h"
#include "fs/vfs/file.h"
#include "fs/vfs_ext4_ext.h"
#include "fs/fcntl.h"

uint ticks0;

uint64 sys_exit(void) {
    int n;
    argint(0, &n);
    exit(n);
    return 0;  // not reached
}

uint64 sys_getpid(void) { return myproc()->pid; }

uint64 sys_getppid(void) {
    struct proc *p = myproc();
    if (p->parent == 0) return 0;  // init process has no parent
    return p->parent->pid;
}

uint64 sys_fork(void) { return fork(); }

uint64 sys_wait(void) {
    uint64 p;
    argaddr(0, &p);
    // wait() is equivalent to waitpid(-1, wstatus, 0)
    return waitpid(-1, p, 0);
}

uint64 sys_waitpid(void) {
    int pid;
    uint64 wstatus_addr;
    int options;

    argint(0, &pid);
    argaddr(1, &wstatus_addr);
    argint(2, &options);

    return waitpid(pid, wstatus_addr, options);
}

uint64 sys_wait4(void) {
    int pid;
    uint64 wstatus_addr;
    int options;
    uint64 rusage_addr;

    argint(0, &pid);
    argaddr(1, &wstatus_addr);
    argint(2, &options);
    argaddr(3, &rusage_addr);

    // Use the new wait4 implementation
    // For now, ignore rusage parameter
    return wait4(pid, wstatus_addr, options);
}

uint64 sys_sbrk(void) {
    uint64 addr;
    int n;

    argint(0, &n);
    addr = myproc()->sz;
    if (growproc(n) < 0) return -1;
    return addr;
}

uint64 sys_sleep(void) {
    int n;
    uint ticks0;

    argint(0, &n);
    // printf("sys_sleep acquire the tickslock\n");
    acquire(&tickslock);
    ticks0 = ticks;
    while (ticks - ticks0 < n) {
        if (myproc()->killed) {
            // printf("sys_sleep release the tickslock\n");
            release(&tickslock);
            return -1;
        }
        sleep(&ticks, &tickslock);
    }
    // printf("sys_sleep release the tickslock\n");
    release(&tickslock);
    return 0;
}

uint64 sys_kill(void) {
    int pid;

    argint(0, &pid);
    return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64 sys_uptime(void) {
    uint xticks;

    // printf("sys_uptime acquire the tickslock\n");
    acquire(&tickslock);
    xticks = ticks;
    // printf("sys_uptime release the tickslock\n");
    release(&tickslock);
    return xticks;
}

uint64 sys_gettimeofday(void) {
    uint64 tv_addr, tz_addr;
    struct timeval tv;
    static uint64 last_timestamp = 0;  // 确保单调性

    argaddr(0, &tv_addr);
    argaddr(1, &tz_addr);

    if (tv_addr == 0) {
        return -1;  // EFAULT - Invalid pointer
    }

    // 使用真实硬件时间源：
    // QEMU 提供了 -rtc base=utc，我们可以通过 r_time() 获取真实时间
    uint64 current_time = r_time();

    // 根据 include/time.h 中的定义，FREQUENCY = 10000000L
    // 这意味着 r_time() 返回的是以 10MHz 频率计数的时钟周期

    // 将硬件时间转换为 Unix 时间戳
    // 假设系统启动时间为2022年1月1日作为基准
    uint64 base_timestamp = 1640995200ULL;  // 2022-01-01 00:00:00 UTC

    // 转换公式：时间 = 基准时间 + (硬件计数器 / 频率)
    uint64 elapsed_sec = current_time / FREQUENCY;                           // 系统启动后经过的秒数
    uint64 elapsed_usec = (current_time % FREQUENCY) * 1000000 / FREQUENCY;  // 当前秒内的微秒

    // 计算 Unix 时间戳
    uint64 unix_sec = base_timestamp + elapsed_sec;
    uint64 unix_usec = elapsed_usec;

    // 计算总的微秒时间戳用于单调性检查
    uint64 total_timestamp = unix_sec * 1000000 + unix_usec;

    // 严格保证单调性：每次调用都必须返回比上次更大的时间
    if (total_timestamp <= last_timestamp) {
        // 如果硬件时间没有前进（在快速连续调用的情况下可能发生）
        // 则基于上次时间递增至少1微秒
        total_timestamp = last_timestamp + 1;
        unix_sec = total_timestamp / 1000000;
        unix_usec = total_timestamp % 1000000;
    }
    last_timestamp = total_timestamp;

    tv.tv_sec = unix_sec;
    tv.tv_usec = unix_usec;

    // Copy the result to user space
    if (copyout(myproc()->pagetable, tv_addr, (char *)&tv, sizeof(tv)) < 0) {
        return -1;  // EFAULT - Copy to user space failed
    }

    // Handle timezone parameter (obsolete but still supported)
    if (tz_addr != 0) {
        struct timezone tz;
        tz.tz_minuteswest = 0;  // UTC timezone
        tz.tz_dsttime = 0;      // No DST information
        if (copyout(myproc()->pagetable, tz_addr, (char *)&tz, sizeof(tz)) < 0) {
            return -1;  // EFAULT - Copy to user space failed
        }
    }

    return 0;  // Success
}

uint64 sys_shutdown(void) {
#ifdef RISCV
    printf("Shutdown system call invoked, shutting down xv6...\n");

    // Use OpenSBI system reset functionality
    SBI_SHUTDOWN();

    // Fallback mechanisms if shutdown doesn't work
    SBI_HART_STOP();
    while (1) {
        asm volatile("wfi");
    }
#endif
#ifdef LOONGARCH
    *(volatile uint8 *)(0x8000000000000000 | 0x100E001C) = 0x34;
#endif
    return 0;
}

uint64 sys_brk(void) {
    uint64 addr;
    struct proc *p = myproc();

    argaddr(0, &addr);

    // If addr is 0, return current break (end of heap)
    if (addr == 0) {
        return p->sz;
    }

    // Acquire process lock to prevent race conditions
    acquire(&p->lock);

    uint64 old_sz = p->sz;

    // Check if the new address is valid
    if (addr < old_sz) {
        // Shrinking - deallocate memory
        uint64 new_sz = uvmdealloc(p->pagetable, old_sz, addr);
        if (new_sz != addr) {
            release(&p->lock);
            return -1;
        }
        p->sz = new_sz;
    } else if (addr > old_sz) {
        // Growing - allocate memory
        uint64 new_sz;
#ifdef RISCV
        new_sz = uvmalloc(p->pagetable, old_sz, addr, PTE_W);
#elif defined(LOONGARCH)
        new_sz = uvmalloc(p->pagetable, old_sz, addr, PTE_P | PTE_W | PTE_PLV | PTE_MAT | PTE_D);
#endif
        if (new_sz == 0) {
            release(&p->lock);
            return -1;
        }
        p->sz = new_sz;
    }

    uint64 result = p->sz;
    release(&p->lock);

    return result;
}

int sys_clone(void) {
    unsigned long flags;
    void *stack;
    int *ptid;
    unsigned long tls;
    int *ctid;

    // 获取clone系统调用的参数
    argaddr(0, (uint64 *)&flags);  // flags 参数
    argaddr(1, (uint64 *)&stack);  // stack 参数
    argaddr(2, (uint64 *)&ptid);   // ptid 参数
    argaddr(3, &tls);              // tls 参数
    argaddr(4, (uint64 *)&ctid);   // ctid 参数

    // 调用内核clone函数
    return clone(flags, stack, ptid, tls, ctid);
}

uint64 sys_nanosleep(void) {
    uint64 req_addr, rem_addr;
    argaddr(0, &req_addr);
    argaddr(1, &rem_addr);
    struct timespec req, rem;
    if (copyin(myproc()->pagetable, (char*)(&req), req_addr, sizeof(req)) < 0) {
        return -1;
    }
    if (copyin(myproc()->pagetable, (char*)(&rem), rem_addr, sizeof(rem)) < 0) {
        return -1;
    }
    uint64 n = req.tv_sec;
    acquire(&tickslock);
    ticks0 = ticks;
    while(ticks - ticks0 < n){
        if(killed(myproc())){
            release(&tickslock);
            return -1;
        }
        sleep(&ticks, &tickslock);
    }
    release(&tickslock);
    return 0;
}


uint64 sys_sched_yield(void) {
    yield();
    return 0;
}

uint64 sys_times(void) {
    uint64 tms_addr;
    struct tms times_buf;

    argaddr(0, &tms_addr);

    if (tms_addr == 0) {
        return -1;  // EFAULT - Invalid pointer
    }

    // Get current tick count for elapsed time calculation
    uint curr_ticks;
    // printf("sys_times acquire the tickslock\n");
    acquire(&tickslock);
    curr_ticks = ticks;
    // printf("sys_times release the tickslock\n");
    release(&tickslock);

    // For a basic implementation, we'll provide reasonable values
    // In a real OS, these would track actual CPU time usage

    // Convert ticks to clock_t units (usually 1/100 second)
    // For simplicity, we'll just use tick counts directly
    times_buf.tms_utime = curr_ticks / 10;  // User time (somewhat arbitrary)
    times_buf.tms_stime = curr_ticks / 20;  // System time (somewhat arbitrary)
    times_buf.tms_cutime = 0;               // Children user time
    times_buf.tms_cstime = 0;               // Children system time

    // Copy the result to user space
    if (copyout(myproc()->pagetable, tms_addr, (char *)&times_buf, sizeof(times_buf)) < 0) {
        return -1;  // EFAULT - Copy to user space failed
    }

    // Return elapsed real time since an arbitrary point in the past
    // POSIX requires this to be in clock ticks
    return curr_ticks;
}

uint64 sys_uname(void) {
    uint64 utsname_addr;
    struct utsname uts;

    argaddr(0, &utsname_addr);

    if (utsname_addr == 0) {
        return -1;  // EFAULT - Invalid pointer
    }

    // Fill in the utsname structure with system information
    // Clear the structure first
    memset(&uts, 0, sizeof(uts));

    // Set system information
    strncpy(uts.sysname, "xv6", sizeof(uts.sysname) - 1);
    strncpy(uts.nodename, "xv6-node", sizeof(uts.nodename) - 1);
    strncpy(uts.release, "1.0", sizeof(uts.release) - 1);
    strncpy(uts.version, "xv6-riscv", sizeof(uts.version) - 1);
    strncpy(uts.machine, "riscv64", sizeof(uts.machine) - 1);

    // Copy the result to user space
    if (copyout(myproc()->pagetable, utsname_addr, (char *)&uts, sizeof(uts)) < 0) {
        return -1;  // EFAULT - Copy to user space failed
    }

    return 0;  // Success
}

// Find a free VMA slot
static int find_free_vma(struct proc *p) {
    for (int i = 0; i < NVMA; i++) {
        if (!p->vmas[i].valid) {
            return i;
        }
    }
    return -1;
}

// Find VMA by address
static int find_vma_by_addr(struct proc *p, uint64 addr) {
    for (int i = 0; i < NVMA; i++) {
        if (p->vmas[i].valid && p->vmas[i].addr <= addr &&
            addr < p->vmas[i].addr + p->vmas[i].length) {
            return i;
        }
    }
    return -1;
}

// Find a suitable virtual address for mmap
static uint64 find_mmap_addr(struct proc *p, uint64 length) {
    // Start searching from TRAPFRAME downwards
    uint64 start = TRAPFRAME;

    // Round down to page boundary
    start = PGROUNDDOWN(start);

    // Try to find a free region
    for (uint64 addr = start - length; addr >= p->sz; addr -= PGSIZE) {
        addr = PGROUNDDOWN(addr);

        // Check if this range conflicts with any existing VMA
        int conflict = 0;
        for (int i = 0; i < NVMA; i++) {
            if (p->vmas[i].valid) {
                uint64 vma_end = p->vmas[i].addr + p->vmas[i].length;
                if (!(addr + length <= p->vmas[i].addr || addr >= vma_end)) {
                    conflict = 1;
                    break;
                }
            }
        }

        if (!conflict) {
            return addr;
        }
    }

    return 0;  // No suitable address found
}

uint64 sys_mmap(void) {
    uint64 addr;
    size_t length;
    int prot, flags, fd;
    off_t offset;
    struct proc *p = myproc();
    struct file *f = 0;

    // Get arguments
    argaddr(0, &addr);
    argaddr(1, (uint64 *)&length);
    argint(2, &prot);
    argint(3, &flags);
    argint(4, &fd);
    argaddr(5, (uint64 *)&offset);

    // Basic validation
    if (length == 0) {
        return (uint64)MAP_FAILED;
    }

    // Round up length to next page boundary
    length = PGROUNDUP(length);

    // Check if we need a file
    if (!(flags & MAP_PRIVATE) && fd >= 0) {
        if (fd < 0 || fd >= NOFILE || p->ofile[fd] == 0) {
            return (uint64)MAP_FAILED;
        }
        f = p->ofile[fd];

        // Check file permissions
        if ((prot & PROT_WRITE) && !get_fops()->writable(f)) {
            return (uint64)MAP_FAILED;
        }
        if ((prot & PROT_READ) && !get_fops()->readable(f)) {
            return (uint64)MAP_FAILED;
        }
    }

    // Find a free VMA slot
    int vma_idx = find_free_vma(p);
    if (vma_idx < 0) {
        return (uint64)MAP_FAILED;
    }

    // If addr is 0, find a suitable address
    if (addr == 0) {
        addr = find_mmap_addr(p, length);
        if (addr == 0) {
            return (uint64)MAP_FAILED;
        }
    } else {
        // Validate provided address
        addr = PGROUNDDOWN(addr);

        // Check if address range is available
        for (int i = 0; i < NVMA; i++) {
            if (p->vmas[i].valid) {
                uint64 vma_end = p->vmas[i].addr + p->vmas[i].length;
                if (!(addr + length <= p->vmas[i].addr || addr >= vma_end)) {
                    return (uint64)MAP_FAILED;
                }
            }
        }

        // Check if it conflicts with existing process memory
        if (addr < p->sz) {
            return (uint64)MAP_FAILED;
        }
    }

    // Convert protection flags to PTE flags
    int pte_flags = PTE_U;  // User accessible
    if (prot & PROT_READ) pte_flags |= PTE_R;
    if (prot & PROT_WRITE) pte_flags |= PTE_W;
    if (prot & PROT_EXEC) pte_flags |= PTE_X;

    // Allocate and map pages manually
    char *mem;
    for (uint64 va = addr; va < addr + length; va += PGSIZE) {
        mem = kalloc();
        if (mem == 0) {
            // Clean up previously allocated pages
            uvmunmap(p->pagetable, addr, (va - addr) / PGSIZE, 1);
            return (uint64)MAP_FAILED;
        }
        memset(mem, 0, PGSIZE);
        if (mappages(p->pagetable, va, PGSIZE, (uint64)mem, pte_flags) != 0) {
            kfree(mem);
            uvmunmap(p->pagetable, addr, (va - addr) / PGSIZE, 1);
            return (uint64)MAP_FAILED;
        }
    }

    // If mapping a file, duplicate the file descriptor for the VMA
    if (f) {
        f = get_fops()->dup(f);
        if (!f) {
            uvmunmap(p->pagetable, addr, length / PGSIZE, 1);
            return (uint64)MAP_FAILED;
        }

        // Read file content into mapped memory
        // Use vfs_ext_readat to read from the specified offset
        // This function correctly handles file positioning internally
        int bytes_read = vfs_ext_readat(f, 1, addr, PGSIZE, offset);

        if (bytes_read < 0) {
            // Continue anyway as mmap can succeed even with read failure
        }
    }

    // Record the VMA
    p->vmas[vma_idx].addr = addr;
    p->vmas[vma_idx].length = length;
    p->vmas[vma_idx].prot = prot;
    p->vmas[vma_idx].flags = flags;
    p->vmas[vma_idx].f = f;
    p->vmas[vma_idx].offset = offset;
    p->vmas[vma_idx].valid = 1;

    return addr;
}

uint64 sys_munmap(void) {
    uint64 addr;
    size_t length;
    struct proc *p = myproc();

    // Get arguments
    argaddr(0, &addr);
    argaddr(1, (uint64 *)&length);

    // Basic validation
    if (length == 0) {
        return -1;
    }

    // Round up length to page boundary (same as mmap)
    length = PGROUNDUP(length);

    addr = PGROUNDDOWN(addr);

    // Find the VMA that contains this address
    int vma_idx = find_vma_by_addr(p, addr);
    if (vma_idx < 0) {
        return -1;
    }

    struct vma *vma = &p->vmas[vma_idx];

    // Check if the unmap range matches exactly
    if (vma->addr != addr || vma->length != length) {
        // For simplicity, we only support exact matches
        // A full implementation would handle partial unmapping
        return -1;
    }

    // Close the file if it's a file mapping
    if (vma->f) {
        get_fops()->close(vma->f);
    }

    // Unmap the pages
    uvmunmap(p->pagetable, addr, length / PGSIZE, 1);

    // Mark VMA as invalid
    vma->valid = 0;
    vma->f = 0;

    return 0;
}

uint64
sys_set_tid_address(void)
{
  struct proc *p = myproc();
  uint64 tidptr;

  argaddr(0, &tidptr);

  p->clear_child_tid = (int*)tidptr;

  return p->pid;
}

// getuid - 返回real user ID
uint64
sys_getuid(void)
{
  struct proc *p = myproc();
  return p->uid;
}

// setuid - 符合POSIX标准的实现
uint64
sys_setuid(void)
{
  int uid;
  struct proc *p = myproc();
  
  argint(0, &uid);
    
  // 负数uid无效
  if(uid < 0)
    return -1;
  
  acquire(&p->lock);
  
  // 1. 如果进程有超级用户权限（euid == 0）
  if(p->euid == 0) {
    // root可以设置任意uid，同时更新所有三个ID
    p->uid = uid;
    p->euid = uid;
    p->suid = uid;
    release(&p->lock);
    return 0;
  }
  
  // 2. 非特权进程
  // 只能设置euid为: real uid 或 saved set-user-ID
  if(uid == p->uid || uid == p->suid) {
    p->euid = uid;
    release(&p->lock);
    return 0;
  }
  
  release(&p->lock);
  return -1;  // EPERM
}

// getgid - 返回real group ID
uint64
sys_getgid(void)
{
  struct proc *p = myproc();
  return p->gid;
}

// setgid - 符合POSIX标准的实现
uint64
sys_setgid(void)
{
  int gid;
  struct proc *p = myproc();
  
  argint(0, &gid);
    
  if(gid < 0)
    return -1;
  
  acquire(&p->lock);
  
  // 1. 超级用户权限
  if(p->euid == 0) {
    p->gid = gid;
    p->egid = gid;
    p->sgid = gid;
    release(&p->lock);
    return 0;
  }
  
  // 2. 非特权进程
  if(gid == p->gid || gid == p->sgid) {
    p->egid = gid;
    release(&p->lock);
    return 0;
  }
  
  release(&p->lock);
  return -1;  // EPERM
}

// geteuid - 获取effective user ID
uint64
sys_geteuid(void)
{
  struct proc *p = myproc();
  return p->euid;
}

// getegid - 获取effective group ID  
uint64
sys_getegid(void)
{
  struct proc *p = myproc();
  return p->egid;
}

// setreuid - 设置real和effective user ID
uint64
sys_setreuid(void)
{
  int ruid, euid;
  struct proc *p = myproc();
  
  argint(0, &ruid);
  argint(1, &euid);
  
  acquire(&p->lock);
  
  // -1 表示不改变对应的ID
  int new_ruid = (ruid == -1) ? p->uid : ruid;
  int new_euid = (euid == -1) ? p->euid : euid;
  
  // 权限检查
  if(p->euid == 0) {
    // root可以设置任意值
    if(ruid != -1) p->uid = new_ruid;
    if(euid != -1) {
      p->euid = new_euid;
      p->suid = new_euid;  // POSIX: 当euid改变时更新suid
    }
  } else {
    // 非root只能在当前real/effective/saved之间切换
    if((ruid != -1 && ruid != p->uid && ruid != p->euid) ||
       (euid != -1 && euid != p->uid && euid != p->euid && euid != p->suid)) {
      release(&p->lock);
      return -1;
    }
    if(ruid != -1) p->uid = new_ruid;
    if(euid != -1) p->euid = new_euid;
  }
  
  release(&p->lock);
  return 0;
}

// setregid - 设置real和effective group ID
uint64
sys_setregid(void)
{
  int rgid, egid;
  struct proc *p = myproc();
  
  argint(0, &rgid);
  argint(1, &egid);
  
  acquire(&p->lock);
  
  int new_rgid = (rgid == -1) ? p->gid : rgid;
  int new_egid = (egid == -1) ? p->egid : egid;
  
  if(p->euid == 0) {
    if(rgid != -1) p->gid = new_rgid;
    if(egid != -1) {
      p->egid = new_egid;
      p->sgid = new_egid;
    }
  } else {
    if((rgid != -1 && rgid != p->gid && rgid != p->egid) ||
       (egid != -1 && egid != p->gid && egid != p->egid && egid != p->sgid)) {
      release(&p->lock);
      return -1;
    }
    if(rgid != -1) p->gid = new_rgid;
    if(egid != -1) p->egid = new_egid;
  }
  
  release(&p->lock);
  return 0;
}

int
sys_exit_group(void)
{
    int status;
    
    argint(0, &status);

    exit(status);
    return 0;
}

uint64 sys_fcntl(void) {
    int fd, cmd, arg, ret=0;
    int new_fd;
    struct file *f;
    if (argfd(0, &fd, &f) < 0) {
      return -1;
    }
    argint(1, &cmd);
    argint(2, &arg);
    switch (cmd) {
      case F_DUPFD:
        if ((fd = fdalloc2(f, arg)) < 0) {
          return -1;
        }
        get_fops()->dup(f);
        ret = fd;
        break;
      case F_DUPFD_CLOEXEC:
  
        if ((new_fd = fdalloc2(f, arg)) > 0) {
          get_fops()->dup(f);
        }
        ret = new_fd;
        break;
      case F_GETFD:
        ret = 0;
        break;
      case F_SETFD:
        ret = 0;
        break;
      case F_GETFL:
        ret = f->f_flags;
        break;
      case F_SETFL:
        if ((((arg & O_NONBLOCK) == O_NONBLOCK) || ((arg & O_APPEND) == O_APPEND))) {
          f->f_flags |= arg;
          vfs_ext_lseek(f, 0, SEEK_END);
          ret = 0;
        }
        ret = 0;
        break;
      default:
        return 0;
    }
    return ret;
  }