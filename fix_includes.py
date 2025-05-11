import os
import re
import pathlib

# 定义 include/ 目录中的头文件映射
# 键是头文件名（不含路径），值是相对于 include/ 的正确路径
INCLUDE_MAP = {
    'defs.h': 'defs.h',
    'elf.h': 'elf.h',
    'fcntl.h': 'fcntl.h',
    'buf.h': 'fs/buf.h',
    'file.h': 'fs/file.h',
    'fs.h': 'fs/fs.h',
    'virtio.h': 'fs/virtio.h',
    'sbi.h': 'lib/sbi.h',
    'sleeplock.h': 'lock/sleeplock.h',
    'spinlock.h': 'lock/spinlock.h',
    'memlayout.h': 'memlayout.h',
    'param.h': 'param.h',
    'proc.h': 'proc/proc.h',
    'riscv.h': 'riscv.h',
    'stat.h': 'stat.h',
    'syscall.h': 'syscall/syscall.h',
    'types.h': 'types.h'
}

# 正则表达式匹配 #include 语句
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*(["<])([^">]+)([">])\s*$')

def get_correct_include_path(header):
    """根据头文件名返回正确的 include/ 相对路径"""
    return INCLUDE_MAP.get(header, None)

def process_file(filepath):
    """处理单个文件，修改 #include 路径"""
    modified = False
    lines = []
    
    with open(filepath, 'r', encoding='utf-8') as f:
        for line in f:
            match = INCLUDE_RE.match(line)
            if match:
                quote_type, header, _ = match.groups()
                # 提取头文件的基本名称（忽略路径）
                base_header = os.path.basename(header)
                correct_path = get_correct_include_path(base_header)
                
                if correct_path and header != correct_path:
                    # 替换为正确的路径，使用 <> 风格
                    new_line = f'#include <{correct_path}>\n'
                    lines.append(new_line)
                    modified = True
                    print(f'{filepath}: Replaced "{header}" with "<{correct_path}>"')
                    continue
            
            lines.append(line)
    
    # 如果文件被修改，写回文件
    if modified:
        with open(filepath, 'w', encoding='utf-8') as f:
            f.writelines(lines)
        print(f'{filepath}: Updated')
    
    return modified

def main():
    """主函数，递归扫描目录并处理文件"""
    directories = ['kernel', 'user']  # 需要扫描的目录
    total_modified = 0
    
    for directory in directories:
        if not os.path.exists(directory):
            print(f'Warning: Directory {directory} does not exist, skipping')
            continue
            
        for root, _, files in os.walk(directory):
            for filename in files:
                if filename.endswith(('.c', '.S')):
                    filepath = os.path.join(root, filename)
                    if process_file(filepath):
                        total_modified += 1
    
    print(f'\nDone. Modified {total_modified} files.')

if __name__ == '__main__':
    main()