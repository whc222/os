# SpringOS

队伍名称：静春山
学校名称：中山大学
队伍成员：陈思谋

SpringOS是基于xv6-riscv的操作系统，支持RISC-V架构。

## 项目特性

- **RISC-V架构**: 支持RISC-V 64位多处理器
- **现代文件系统**: 集成EXT4文件系统支持
- **VFS架构**: 实现虚拟文件系统抽象层
- **多核支持**: SMP多处理器调度和同步
- **系统调用**: 完整的Linux兼容系统调用接口

## 构建和运行

```bash
make clean         # 清理构建文件
make all           # 构建内核
make qemu          # 在QEMU中运行系统
make qemu-gdb      # 进行gdb调试
```

## 项目文档

技术文档位于 `/doc` 目录：

- [项目总结](doc/项目总结.md) - 项目总结
- [演示幻灯片](summary.pptx) - 演示幻灯片
- [演示视频](https://pan.baidu.com/s/1MuKaoRHOWxm33fQTyf67zQ?pwd=cc78) - 演示视频

- [VFS架构设计](doc/VFS架构.md) - 虚拟文件系统实现
- [EXT4文件系统](doc/EXT4文件系统.md) - EXT4文件系统集成
- [内存管理](doc/内存管理.md) - 物理和虚拟内存管理
- [进程管理](doc/进程管理.md) - 进程调度和同步机制
- [启动流程](doc/Boot流程.md) - 系统启动过程详解

## 参考项目

本项目基于以下开源项目：

- [xv6-riscv](https://github.com/mit-pdos/xv6-riscv) : MIT的教学操作系统，提供了基础的内核框架
- [lwext4](https://github.com/gkostka/lwext4): 轻量级EXT4文件系统库，用于现代文件系统支持
- [cabbageOS](https://gitlab.eduxiji.net/T202410487992456/cabbageos)：2024优秀参赛作品，SpringOS参考了VFS以及EXT4文件系统实现
- [HatOS](https://gitlab.eduxiji.net/T202410533992579/hatos)：2024优秀参赛作品，SpringOS参考了项目设计结构

## 参考资料

- [xv6 Book](https://pdos.csail.mit.edu/6.828/2021/xv6/book-riscv-rev2.pdf) - xv6操作系统教程
- [RISC-V ISA Manual](https://riscv.org/specifications/) - RISC-V指令集架构规范
- [SBI Specification](https://github.com/riscv-non-isa/riscv-sbi-doc) - RISC-V SBI接口规范
- [Linux System Call Reference](https://man7.org/linux/man-pages/man2/syscalls.2.html) - Linux系统调用参考

## 许可证

/kernel/fs/lwext4 和 /include/fs/ext4 目录下的文件采用 GPL-2.0 许可证，这使得整个 SpringOS 也采用 [GPL-2.0](https://opensource.org/license/gpl-2-0) 许可证
