#include "types.h"
#include "riscv.h"
#include "defs.h"

void* kalloc_lwext4(size_t size) {
  // A very simple, non-functional allocator for now, or just panic
  // For now, let's make it panic so we know it's called
  panic("kalloc_lwext4 not yet implemented");
  return 0; // Unreachable
}

void kfree_lwext4(void *ptr) {
  // For now, let's make it panic
  if (ptr) // Basic check
    panic("kfree_lwext4 not yet implemented");
}

void* kcalloc_lwext4(size_t nmemb, size_t size) {
  // For now, let's make it panic
  panic("kcalloc_lwext4 not yet implemented");
  return 0; // Unreachable
}