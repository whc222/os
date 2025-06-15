#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include <lock/lock.h>
#include <proc/proc.h>
#include "lib/sbi.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return wait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int n;

  argint(0, &n);
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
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

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

uint64
sys_shutdown(void)
{
    printf("Shutdown system call invoked, shutting down xv6...\n");
    
    // Use OpenSBI system reset functionality
    SBI_SHUTDOWN();
    
    // Fallback mechanisms if shutdown doesn't work
    SBI_HART_STOP();
    while(1) {
        asm volatile("wfi");
    }
    
    return 0;
}

uint64
sys_brk(void)
{
  uint64 addr;
  struct proc *p = myproc();
  
  argaddr(0, &addr);
  
  // If addr is 0, return current break (end of heap)
  if(addr == 0) {
    return p->sz;
  }
  
  // Check if the new address is valid
  if(addr < p->sz) {
    // Shrinking - deallocate memory
    if(uvmdealloc(p->pagetable, p->sz, addr) != addr) {
      return -1;
    }
    p->sz = addr;
  } else if(addr > p->sz) {
    // Growing - allocate memory
    uint64 newsz = uvmalloc(p->pagetable, p->sz, addr, PTE_W);
    if(newsz == 0) {
      return -1;
    }
    p->sz = newsz;
  }
  
  return addr;
}

int
sys_clone(void)
{
    void (*child_func)(void *);
    void *arg;
    void *stack;
    int stack_size;
    int flags;

    // 从用户空间获取参数
    argstr(0, (void*)&child_func, sizeof(void*));
    argstr(1, (void*)&arg, sizeof(void*));
    argstr(2, (void*)&stack, sizeof(void*));
    argint(3, &stack_size);
    argint(4, &flags);

    // 创建一个新的进程
    int pid = fork();

    if (pid == 0) {
        // 子进程
        // 设置栈指针
        // asm volatile("addi sp, %0" : : "r"(stack + stack_size));

        // 调用子函数
        child_func(arg);

        // 子函数返回后退出
        exit(0);
    } else if (pid > 0) {
        // 父进程返回子进程的pid
        return pid;
    } else {
        // fork失败
        return -1;
    }
    return 0;
}