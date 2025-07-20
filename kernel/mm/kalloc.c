// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include <lock/lock.h>
#include "platform.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[];  // first address after kernel.
                    // defined by kernel.ld.

struct run {
    struct run *next;
};

struct {
    struct spinlock lock;
    struct run *freelist;
} kmem[NCPU];

char *kmem_name[] = {
    "kmem_0",
    "kmem_1",
    "kmem_2",
    "kmem_3",
    "kmem_4",
    "kmem_5",
    "kmem_6",
    "kmem_7",
};

void kinit() {
    for (int i = 0; i < NCPU; i++) {
        initlock(&kmem[i].lock, kmem_name[i]);
    }
#ifdef RISCV
    freerange(end, (void *)PHYSTOP);
#elif defined(LOONGARCH)
    freerange((void *)PHYSBASE, (void *)PHYSTOP);
#endif
}

void freerange(void *pa_start, void *pa_end) {
    char *p;
    p = (char *)PGROUNDUP((uint64)pa_start);
    for (; p + PGSIZE <= (char *)pa_end; p += PGSIZE) kfree(p);
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void kfree(void *pa) {
    struct run *r;

#ifdef RISCV
    if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP) {
        printf("%ld %lx\n", (uint64)pa % PGSIZE, (uint64)PHYSTOP);
        panic("kfree");
    }
#elif defined(LOONGARCH)
    if (((uint64)pa % PGSIZE) != 0 || (uint64)pa < PHYSBASE || (uint64)pa >= PHYSTOP) {
        printf("%ld %lx\n", (uint64)pa % PGSIZE, (uint64)PHYSTOP);
        panic("kfree");
    }
#endif

    // Fill with junk to catch dangling refs.
    memset(pa, 1, PGSIZE);

    r = (struct run *)pa;

    push_off();
    int id = cpuid();

    acquire(&kmem[id].lock);
    r->next = kmem[id].freelist;
    kmem[id].freelist = r;
    release(&kmem[id].lock);

    pop_off();
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *kalloc(void) {
    struct run *r;

    push_off();
    int id = cpuid();

    acquire(&kmem[id].lock);

    if (!kmem[id].freelist) {
        int count = 32;
        for (int i = 0; i < NCPU; i++) {
            if (i == id) continue;
            acquire(&kmem[i].lock);
            if (kmem[i].freelist) {
                struct run *p = kmem[i].freelist;
                struct run *head = p;
                while (p->next && count) {
                    p = p->next;
                    count -= 1;
                }
                kmem[i].freelist = p->next;
                p->next = kmem[id].freelist;
                kmem[id].freelist = head;
            }
            release(&kmem[i].lock);
            if (count == 0) break;
        }
    }

    r = kmem[id].freelist;
    if (r) kmem[id].freelist = r->next;
    release(&kmem[id].lock);

    pop_off();

    if (r) memset((char *)r, 5, PGSIZE);  // fill with junk
    return (void *)r;
}

void *kmalloc(uint64 size) { return kalloc(); }
void *kcalloc(uint n, uint64 size) { return kalloc(); }