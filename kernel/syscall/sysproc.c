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

uint64
sys_shutdown(void)
{
    printf("Shutdown system call invoked, shutting down xv6...\n");
    
    // 使用SBI接口关闭系统
    SBI_SHUTDOWN();
    
    // 如果SBI关机失败，回退到停止所有hart
    printf("SBI shutdown failed, trying hart stop...\n");
    SBI_HART_STOP();
    
    // 最后的手段：无限循环
    printf("All shutdown methods failed, entering infinite loop...\n");
    while(1) {
        asm volatile("wfi"); // 等待中断
    }
    
    return 0;
}