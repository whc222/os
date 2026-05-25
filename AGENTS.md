# Repository Guidelines

## Project Structure & Module Organization
SpringOS is an xv6-derived teaching OS for RISC-V, LoongArch, VisionFive2, and 2K1000 targets. Core kernel code is in `kernel/`, grouped by subsystem: `proc/`, `mm/`, `fs/`, `trap/`, `syscall/`, `lock/`, `drive/`, and architecture-specific directories such as `rv/`, `la/`, `vf2/`, and `2k1000/`. Shared headers are in `include/`. User programs and syscall stubs are in `user/`. Boot code is in `boot/`, image tools are in `mkfs/` and `tools/`, documentation is in `doc/`, and judge/test assets are in `basic/`, `final/`, `judge/`, and top-level `judge*.sh` scripts.

## Build, Test, and Development Commands
- `make all`: builds the main RISC-V and LoongArch kernels.
- `make qemu`: builds and runs the RISC-V target in QEMU.
- `make qemu-la`: builds and runs the LoongArch target in QEMU.
- `make qemu-sh` / `make qemu-la-sh`: runs shell-oriented images.
- `make vf2` / `make 2k1000`: builds board-specific kernels.
- `make clean`: removes generated objects, images, symbols, and kernels.
- `cd basic/user && ./build-oscomp.sh`: builds syscall tests into `basic/user/build/`.

Use `judge.sh`, `judge-la.sh`, `judge-offline.sh`, and `judge_all.sh` only when the needed cross toolchains and emulators are available.

## Coding Style & Naming Conventions
Follow nearby kernel code. C formatting is defined by `.clang-format`: Google-derived style, attached braces, left-aligned pointers, 100-column limit, and no include sorting. `.editorconfig` requires LF endings, final newlines, spaces by default, tabs in `Makefile`, 8-space assembly indentation, and 2-space linker script indentation. Keep names lowercase and subsystem-oriented, matching paths like `kernel/fs/vfs/` and `include/fs/ext4/`.

## Testing Guidelines
Exercise kernel changes with the closest QEMU target first, then the relevant judge script. Syscall tests live in `basic/user/src/oscomp/`; each test usually pairs a C program with a Python checker, for example `open.c` and `open_test.py`. Add new syscall tests using the same pattern. Do not commit generated kernels, images, symbols, or temporary judge files.

## Commit & Pull Request Guidelines
Recent history uses short descriptive messages such as `Update file README.md`, `final commit`, and `test`. Keep commits focused and mention the affected subsystem when useful, for example `fs: fix pipe close wakeup`. Pull requests should include a concise summary, touched architecture targets, commands run, and any required toolchain, emulator, or board notes.

## Agent-Specific Instructions
Do not delete generated artifacts unless explicitly asked. Avoid rewriting vendored EXT4 sources in `kernel/fs/lwext4/` and `include/fs/ext4/` unless the change is directly related to the requested work.
