# GDB Script to monitor the creation of the first user process (init)
# Usage: gdb-multiarch -x monitor_init.gdb kernel/kernel

# 1. 连接到 QEMU
target remote localhost:25000

# 2. 定义一个辅助函数，用于打印状态
define print_state
  echo \n--- State at: 
  where 1
  echo --- Current Process (p):
  print *p
  echo --- Trapframe Content (p->trapframe):
  print *p->trapframe
  echo ---\n
end
document print_state
  Prints info about the current process and its trapframe.
end

# 3. 在 userinit 入口设置断点，并让它自动继续
b userinit
commands 1
  echo \n*** Hit Breakpoint at userinit entry ***\n
  continue
end

# 4. 在 userinit 函数即将返回前设置断点
#    !!! 请根据你的 kernel/proc/proc.c 修改这个行号 !!!
#    例如，在 userinit 函数的最后一个 '}' 所在行设置
b proc.c:261
commands 2
  echo \n*** Hit Breakpoint before returning from userinit ***\n
  # 此时 myproc() 应该就是 initproc
  print_state
  continue
end

# 5. 在 usertrapret 入口设置断点
b usertrapret
commands 3
  echo \n*** Hit Breakpoint at usertrapret entry ***\n
  # 这是 initproc 第一次准备返回用户空间
  print_state
  continue
end

# 6. 让程序开始运行，直到遇到第一个断点
echo "\n*** GDB script loaded. Starting execution... ***\n"
continue