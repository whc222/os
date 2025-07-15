#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "lock/lock.h" // 假设锁的定义在这里
#include "proc/proc.h"
#include "defs.h"
#include "lib/elf.h"
#include "fs/vfs/inode.h"
#include "fs/vfs/ops.h"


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
    int perm = PTE_P | PTE_PLV | PTE_MAT | PTE_D;
    if((flags & 0x1) == 0) {
      perm |= PTE_NX;
    }
    if(flags & 0x2) {
      perm |= PTE_W;
    }
    return perm;
#endif
}

#define AUXV(id, val) \
  do{                     \
    aux[index++] = id;    \
    aux[index++] = val;   \
  }                       \
  while(0);               \

static int loadseg(pde_t *, uint64, struct inode *, uint, uint);

struct commit {
  char *path;
  uint64 last_bss;
  uint64 elf_bss;
  uint64 size;
  uint64 interp;
  uint64 phoff;
  uint64 phentsize;
  uint64 phnum;

  uint64 entry; /* epc */
  uint64 a1;
  uint64 a2;
  uint64 sp;
};

#ifdef RISCV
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
  AUXV(AT_HWCAP, 0);
  AUXV(AT_PAGESZ, PGSIZE);
  AUXV(AT_PHDR, elf.phoff);
  AUXV(AT_PHENT, elf.phentsize);
  AUXV(AT_PHNUM, elf.phnum);
  AUXV(AT_BASE, 0); //Remain for dynamic linking
  AUXV(AT_ENTRY, elf.entry);
  AUXV(AT_UID, 0);
  AUXV(AT_EUID, 0);
  AUXV(AT_GID, 0);
  AUXV(AT_EGID, 0);
  AUXV(AT_SECURE, 0);
  AUXV(AT_RANDOM, sp);
  AUXV(AT_NULL, 0);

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
  p->trapframe->epc = elf.entry;  // initial program counter = main
  p->trapframe->sp = sp; // initial stack pointer
  proc_freepagetable(oldpagetable, oldsz);
  return argc; // this ends up in a0, the first argument to main(argc, argv)

 bad:
  printf("execve: Failed\n");
  if(pagetable)
    proc_freepagetable(pagetable, sz);
  return -1;
}
#endif

#ifdef LOONGARCH
//For loognarch
uint64 user_stack_push_str(pagetable_t pt, uint64 *ustack, char *str, uint64 sp
                        ) {
  uint64 argc = ++ustack[0];
  if (argc > MAXARG + 1) {
    return -1;
  }
  sp -= strlen(str) + 1;
  sp -= sp % 16; // riscv sp must be 16-byte aligned

  if (copyout(pt, sp, str, strlen(str) + 1) < 0) {
    printf("copyout failed\n");
    return -1;
  }
  ustack[argc] = sp;

  ustack[argc + 1] = 0;
  return sp;
}

void alloc_aux(uint64 *aux, uint64 atid, uint64 value) {
  // printf("aux[%d] = %p\n",atid,value);
  uint64 argc = aux[0];
  aux[argc * 2 + 1] = atid;
  aux[argc * 2 + 2] = value;
  aux[argc * 2 + 3] = 0;
  aux[argc * 2 + 4] = 0;
  aux[0]++;
}

uint64 loadaux(pagetable_t pagetable, uint64 sp, uint64 *aux) {
  int argc = aux[0];
  if (!argc)
    return sp;
  /*
  printf("aux argc:%d\n",argc);
  for(int i=1;i<=2*argc+2;i++){
    printf("final raw aux[%d] = %p\n",i,aux[i]);
  }
  */
  sp -= (2 * argc + 2) * sizeof(uint64);
  aux[0] = 0;
  if (copyout(pagetable, sp, (char *)(aux + 1),
              (2 * argc + 2) * sizeof(uint64)) < 0) {
    return -1;
              }
  return sp;
}

enum redir {
  REDIR_OUT,
  REDIR_APPEND,
};



int
execve(char *path, char **argv, char **envp)
{

  char *s, *last;
  int i, off;
  uint64 argc, sz = 0, sp, ustack[MAXARG], stackbase;
  struct elfhdr elf;
  struct inode *ip;
  struct proghdr ph;
  pagetable_t pagetable = 0, oldpagetable;
  struct proc *p = myproc();

  if ((ip = namei(path)) == 0) {
    printf("execve: namei failed for '%s'\n", path);
    return -1;
  }
  ip->i_op->lock(ip);


  // Check ELF header
  if(ip->i_op->read(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf)) {
    printf("execve: failed to read ELF header\n");
    goto bad;
  }

  if(elf.magic != ELF_MAGIC) {
    printf("execve: invalid ELF magic: 0x%x (expected 0x%x)\n", elf.magic, ELF_MAGIC);
    goto bad;
  }

  if((pagetable = proc_pagetable(p)) == 0)
    goto bad;
  uint64 elf_bss = 0, last_bss = 0;
  struct commit com;
  uint64 low_vaddr = 0xffffffffffffffff;
  uint64 start_vaddr = 0;


  // printf("alloc: %p\n", pagetable);
  // Load program into memory.
  for(i=0, off=elf.phoff; i<elf.phnum; i++, off+=sizeof(ph)){
    if(ip->i_op->read(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
      goto bad;
    if (ph.type == ELF_PROG_LOAD) {
      if (ph.memsz < ph.filesz) {
        printf("ph.memsz < ph.filesz\n");
        return -1;
      }
      if (ph.vaddr + ph.memsz < ph.vaddr) {
        printf("ph.vaddr + ph.memsz < ph.vaddr\n");
        return -1;
      }
      if (ph.vaddr < low_vaddr){
        low_vaddr = ph.vaddr;
      }
      if  (start_vaddr == 0){
        start_vaddr = ph.vaddr;
      }
      uint64 sz1;
      // Fix: Use sz as start address, not start_vaddr, and update sz after allocation
      if ((sz1 = uvmalloc(pagetable, sz, ph.vaddr + ph.memsz, PTE_P|PTE_W|PTE_PLV|PTE_MAT|PTE_D)) == 0) {
        goto bad;
      }
      sz = sz1;  // Update sz to the new allocated size
      uint margin_size = 0;
      if((ph.vaddr % PGSIZE) != 0){
        margin_size = ph.vaddr % PGSIZE;
      }

      if(loadseg(pagetable, PGROUNDDOWN(ph.vaddr), ip, PGROUNDDOWN(ph.off), ph.filesz + margin_size) < 0)
        goto bad;

      uint64 tmp = ph.vaddr + ph.filesz;
      if (tmp > elf_bss) elf_bss = tmp;
      tmp = ph.vaddr + ph.memsz;
      if (tmp > last_bss) last_bss = tmp;
    } else if (ph.type == ELF_PROG_PHDR) {
    }

  }
  com.elf_bss = elf_bss;
  com.last_bss = last_bss;
  com.size = sz;
  com.entry = elf.entry;
  com.phentsize = elf.phentsize;
  com.phnum = elf.phnum;
  com.path = path;

  sz = PGROUNDUP(sz);

  // printf("%p %p %p", elf_bss, last_bss, sz);

  // printf("%p\n", sz);

  ip->i_op->unlock(ip);
  ip = 0;

  p = myproc();
  uint64 oldsz = p->sz;

  // Allocate 32 pages at the next page boundary.
  // Make the first inaccessible as a stack guard.
  // Use the second as the user stack.

  sp = USTACK_TOP;
  stackbase = USTACK;
  uint64 sz1;


  if((sz1 = uvmalloc(pagetable, USTACK, USTACK + USTACK_PAGE * PGSIZE, PTE_P|PTE_W|PTE_PLV|PTE_MAT|PTE_D)) == 0)
    goto bad;

  uvmclear(pagetable, USTACK);

  // printf("%p\n", sp);
  uint64 envp2[33];
  envp2[0] = 0;
  sp = user_stack_push_str(pagetable, envp2, "UB_BINDIR=.", sp);
  // printf("%p\n", sp);


  uint64 random[2] = {0xcde142a16cb93072, 0x128a39c127d8bbf2};
  sp -= 16;
  if (copyout(pagetable, sp, (char *)random, 16) < 0) {
    printf("[exec] random copy bad\n");
    goto bad;
  }

  int jump = 0;
  int redirection = -1;
  for(argc = 0; argv[argc]; argc++) {
    if (redirection != -1 && jump == 0) {
      jump = 1;
      continue;
    }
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

  sp -= sp % 16;

  uint64 aux[MAXARG * 2 + 3] = {0, 0, 0};
  alloc_aux(aux, AT_HWCAP, 0);
  alloc_aux(aux, AT_PAGESZ, PGSIZE);
  alloc_aux(aux, AT_PHDR, ph.vaddr);
  alloc_aux(aux, AT_PHENT, elf.phentsize);
  alloc_aux(aux, AT_PHNUM, elf.phnum);
  alloc_aux(aux, AT_BASE, 0);
  alloc_aux(aux, AT_ENTRY, elf.entry);
  alloc_aux(aux, AT_UID, 0);
  alloc_aux(aux, AT_EUID, 0);
  alloc_aux(aux, AT_GID, 0);
  alloc_aux(aux, AT_EGID, 0);
  alloc_aux(aux, AT_SECURE, 0);
  alloc_aux(aux, AT_RANDOM, sp);
  sp = loadaux(pagetable, sp, aux);



  int tmp = envp2[0];
  sp -= (tmp + 1) * sizeof(uint64);
  sp -= sp % 16;

  if (copyout(pagetable, sp, (char *)(envp2 + 1),
              (tmp + 1) * sizeof(uint64)) < 0) {
    printf("copyout failed\n");
    goto bad;
              }

  com.a2 = sp;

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
  com.a1 = sp;

  sp -= sizeof(uint64);
  if(copyout(pagetable, sp, (char*)&argc, sizeof(uint64)) < 0)
    goto bad;

  com.sp = sp;

  // Save program name for debugging.
  for(last=s=path; *s; s++)
    if(*s == '/')
      last = s+1;
  safestrcpy(p->name, last, sizeof(p->name));
    
  // Commit to the user image.
  oldpagetable = p->pagetable;
  p->pagetable = pagetable;
  p->sz = sz;
  p->trapframe->era = elf.entry;
  p->trapframe->sp = sp; // initial stack pointer
  p->trapframe->a1 = com.a1;
  p->trapframe->a2 = com.a2;

  // if (redirection != -1) {
  //   get_fops()->close(p->ofile[1]);
  //   p->ofile[1] = 0;
  //   int fd = 0;
  //   if (redirection == REDIR_OUT) {
  //     fd = open(redir_file, O_WRONLY | O_CREATE);
  //   } else if (redirection == REDIR_APPEND) {
  //     fd = open(redir_file, O_WRONLY | O_CREATE | O_APPEND);
  //   }
  //   if (fd != 1) {
  //     printf("[exec]:fd != 1\n");
  //     goto bad;
  //   }
  // }


  proc_freepagetable(oldpagetable, oldsz);

  return 0; // this ends up in a0, the first argument to main(argc, argv)

 bad:
  printf("execve: Failed\n");
  if(pagetable)
    proc_freepagetable(pagetable, sz);
  return -1;
}
#endif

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
