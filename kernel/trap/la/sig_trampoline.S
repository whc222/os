# LoongArch Signal Trampoline
# Code for signal handling user space transitions

.section sigtrampsec
.globl sig_trampoline
.align 4

sig_trampoline:
    # Signal handler entry point
    # When a signal is delivered, the kernel sets up the stack
    # and jumps here. The signal handler address is in era.
    
    # For now, this is a minimal implementation
    # TODO: Implement proper signal handling for LoongArch
    
    # Simple return for compatibility
    addi.d $a7, $zero, 139  # SYS_rt_sigreturn syscall number  
    syscall 0x0
    
    # If syscall fails, exit
    addi.d $a7, $zero, 93   # SYS_exit
    addi.d $a0, $zero, -1   # exit code -1
    syscall 0x0

# Pad to exactly one page (4096 bytes)
.skip 4096 - (. - sig_trampoline)