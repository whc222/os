#define O_RDONLY  0x000
#define O_WRONLY  0x001
#define O_RDWR    0x002
#define O_CREATE  0x40   // 修改为与测试程序一致
#define O_CREAT   0x40   // Alias for O_CREATE
#define O_TRUNC   0x400
#define O_DIRECTORY 0x004
#define O_CLOEXEC 0x008

#define AT_FDCWD -100