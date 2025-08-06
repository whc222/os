# VF2 board entry point
# u-boot loads kernel at 0x80400000 and jumps here
.section .text
.global _entry
_entry:
    # set up a stack for C.
    # stack0 is declared in start.c,
    # with a 4096-byte stack per CPU.
    # sp = stack0 + (hartid * 4096)
    la sp, stack0
    li t0, 1024*4
    # u-boot传递hartid在a0寄存器中（与xv6-vf2不同，不使用 csrr）
    add t1, a0, zero
    addi t1, t1, 1
    mul t0, t0, t1
    add sp, sp, t0
    # 保持a0不变，作为hartid参数传递给start
    call start
spin:
    j spin