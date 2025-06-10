#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "lock/lock.h" // 假设锁的定义在这里
#include "proc/proc.h"
#include "defs.h"
#include "lib/elf.h"
#include "fs/vfs/inode.h"
#include "fs/vfs/ops.h"

#define ADD_AUXV(id, val) \
  do{                     \
    aux[index++] = id;    \
    aux[index++] = val;   \
  }                       \
  while(0);               \

static int loadseg(pde_t *, uint64, struct inode *, uint, uint);

int flags2perm(int flags)
{
#ifdef RISCV
    int perm = 0;
    if(flags & 0x1)
      perm = PTE_X;
    if(flags & 0x2)
      perm |= PTE_W;
    return perm;
#elif defined(LOONGARCH)
    int perm = PTE_P|PTE_PLV|PTE_MAT|PTE_D;
    if((flags & 0x1) == 0) {
      perm |= PTE_NX;
    }
    if(flags & 0x2) {
      perm |= PTE_W;
    }
    return perm;
#endif
}

int
execve(char *path, char **argv, char **envp)
{
  char *s, *last;
  int i, off;
  uint64 envc, argc, sz = 0, sp, ustack[MAXARG], estack[MAXENV], stackbase;
  struct elfhdr elf;
  struct inode *ip;
  struct proghdr ph;
  pagetable_t pagetable = 0, oldpagetable;
  struct proc *p = myproc();

  if ((ip = namei(path)) == 0) {
    return 0;
  }
  ip->i_op->lock(ip);


  // Check ELF header
  if(ip->i_op->read(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf))
    goto bad;


  if(elf.magic != ELF_MAGIC)
    goto bad;

  if((pagetable = proc_pagetable(p)) == 0)
    goto bad;

  // Load program into memory.
  for(i=0, off=elf.phoff; i<elf.phnum; i++, off+=sizeof(ph)){
    if(ip->i_op->read(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
      goto bad;
    if(ph.type != ELF_PROG_LOAD)
      continue;
    if(ph.memsz < ph.filesz)
      goto bad;
    if(ph.vaddr + ph.memsz < ph.vaddr)
      goto bad;
    uint64 sz1;
    if((sz1 = uvmalloc(pagetable, sz, ph.vaddr + ph.memsz, flags2perm(ph.flags))) == 0)
      goto bad;
    sz = sz1;

    uint margin_size = 0;
    if((ph.vaddr % PGSIZE) != 0){
      margin_size = ph.vaddr % PGSIZE;
    }

    if(loadseg(pagetable, PGROUNDDOWN(ph.vaddr), ip, PGROUNDDOWN(ph.off), ph.filesz + margin_size) < 0)
      goto bad;
  }
  ip->i_op->unlock(ip);
  ip = 0;

  p = myproc();
  uint64 oldsz = p->sz;

  // Allocate 32 pages at the next page boundary.
  // Make the first inaccessible as a stack guard.
  // Use the second as the user stack.
  int stack_pgnum = 32;
  sz = PGROUNDUP(sz);
  uint64 sz1;
  if((sz1 = uvmalloc(pagetable, sz, sz + stack_pgnum * PGSIZE, PTE_W)) == 0)
    goto bad;
  sz = sz1;
  uvmclear(pagetable, sz - (stack_pgnum - 1) * PGSIZE);
  sp = sz;
  stackbase = sp - (stack_pgnum - 1) * PGSIZE;
  sp -= sizeof(uint64);

  for (envc = 0;envp[envc];envc++) {
    if (envc >= MAXENV) {
      goto bad;
    }
    sp -= strlen(envp[envc]) + 1;
    sp -= sp % 16;
    if (sp < stackbase) {
      goto bad;
    }
    if (copyout(pagetable, sp, envp[envc], strlen(envp[envc]) + 1) < 0) {
      goto bad;
    }
    estack[envc] = sp;
  }
  estack[envc] = 0;

  // Push argument strings, prepare rest of stack in ustack.
  for(argc = 0; argv[argc]; argc++) {
    if(argc >= MAXARG)
      goto bad;
    sp -= strlen(argv[argc]) + 1;
    sp -= sp % 16; // riscv sp must be 16-byte aligned
    if(sp < stackbase)
      goto bad;
    if(copyout(pagetable, sp, argv[argc], strlen(argv[argc]) + 1) < 0)
      goto bad;
    ustack[argc] = sp;
  }
  ustack[argc] = 0;
  uint64 aux[MAX_AT * 2];
  int index = 0;
  ADD_AUXV(AT_HWCAP, 0);
  ADD_AUXV(AT_PAGESZ, PGSIZE);
  ADD_AUXV(AT_PHDR, elf.phoff);
  ADD_AUXV(AT_PHENT, elf.phentsize);
  ADD_AUXV(AT_PHNUM, elf.phnum);
  ADD_AUXV(AT_BASE, 0); //Remain for dynamic linking
  ADD_AUXV(AT_ENTRY, elf.entry);
  ADD_AUXV(AT_UID, 0);
  ADD_AUXV(AT_EUID, 0);
  ADD_AUXV(AT_GID, 0);
  ADD_AUXV(AT_EGID, 0);
  ADD_AUXV(AT_SECURE, 0);
  ADD_AUXV(AT_RANDOM, sp);
  ADD_AUXV(AT_NULL, 0);

  sp -= sizeof(aux);
  if(copyout(pagetable, sp, (char*)aux, sizeof(aux)) < 0) {
    goto bad;
  }


  if (envp[0]) {
    sp -= (envc + 1) * sizeof(uint64);
    sp -= sp % 16;
    if (sp < stackbase) {
      goto bad;
    }
    if(copyout(pagetable, sp, (char*)estack, (envc + 1) * sizeof(uint64)) < 0)
      goto bad;
  }

  p->trapframe->a2 = sp;

  // push the array of argv[] pointers.
  sp -= (argc+1) * sizeof(uint64);
  sp -= sp % 16;
  if(sp < stackbase)
    goto bad;
  if(copyout(pagetable, sp, (char *)ustack, (argc+1)*sizeof(uint64)) < 0)
    goto bad;

  // arguments to user main(argc, argv)
  // argc is returned via the system call return
  // value, which goes in a0.
  p->trapframe->a1 = sp;

  sp -= sizeof(uint64);
  if(copyout(pagetable, sp, (char*)&argc, sizeof(uint64)) < 0)
    goto bad;

  // Save program name for debugging.
  for(last=s=path; *s; s++)
    if(*s == '/')
      last = s+1;
  safestrcpy(p->name, last, sizeof(p->name));
    
  // Commit to the user image.
  oldpagetable = p->pagetable;
  p->pagetable = pagetable;
  p->sz = sz;
#ifdef RISCV
  p->trapframe->epc = elf.entry;  // initial program counter = main
#elif defined(LOONGARCH)
  p->trapframe->era = elf.entry;
#endif
  p->trapframe->sp = sp; // initial stack pointer
  proc_freepagetable(oldpagetable, oldsz);
  return argc; // this ends up in a0, the first argument to main(argc, argv)

 bad:
  printf("execve: Failed\n");
  if(pagetable)
    proc_freepagetable(pagetable, sz);
  return -1;
}

// Load a program segment into pagetable at virtual address va.
// va must be page-aligned
// and the pages from va to va+sz must already be mapped.
// Returns 0 on success, -1 on failure.
static int
loadseg(pagetable_t pagetable, uint64 va, struct inode *ip, uint offset, uint sz)
{
  uint i, n;
  uint64 pa;

  for(i = 0; i < sz; i += PGSIZE){
    pa = walkaddr(pagetable, va + i);
    if(pa == 0)
      panic("loadseg: address should exist");
    if(sz - i < PGSIZE)
      n = sz - i;
    else
      n = PGSIZE;
    if(ip->i_op->read(ip, 0, (uint64)pa, offset+i, n) != n)
      return -1;
  }
  
  return 0;
}
