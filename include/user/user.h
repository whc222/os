struct stat;
struct kstat;

// Time structures
struct timeval {
    long tv_sec;  /* seconds */
    long tv_usec; /* microseconds */
};

struct timezone {
    int tz_minuteswest; /* minutes west of Greenwich */
    int tz_dsttime;     /* type of DST correction */
};

struct timespec {
    long tv_sec;  /* seconds */
    long tv_nsec; /* nanoseconds */
};

struct tms {
    long tms_utime;
    long tms_stime;
    long tms_cutime;
    long tms_cstime;
};

struct utsname {
    char sysname[65];  /* Operating system name */
    char nodename[65]; /* Name within network */
    char release[65];  /* OS release */
    char version[65];  /* OS version */
    char machine[65];  /* Hardware identifier */
};

struct linux_dirent64 {
    uint64 d_ino;             // 索引结点号
    int64 d_off;              // 到下一个dirent的偏移
    unsigned short d_reclen;  // 当前dirent的长度
    unsigned char d_type;     // 文linux_dirent64件类型
    char d_name[];            // 文件名
};

// system calls
int fork(void);
int exit(int) __attribute__((noreturn));
int wait(int *);
int pipe2(int *);
int write(int, const void *, int);
int read(int, void *, int);
int close(int);
int kill(int);
int execve(const char *, char **, char **);
int exec(const char *, char **);
int open(const char *, int, ...);
int openat(int, const char *, int, int);
int unlinkat(int, const char *, int);
int fstat(int fd, struct kstat *);
int linkat(int, const char *, int, const char *, int);
int mkdirat(int, const char *, int);
int mknod(const char *, short, short);
int chdir(const char *);
int dup(int);
int getpid(void);
int getppid(void);
char *sbrk(int);
int sleep(int);
int uptime(void);

// ulib.c
int stat(const char *, struct kstat *);
char *strcpy(char *, const char *);
void *memmove(void *, const void *, int);
char *strchr(const char *, char c);
int strcmp(const char *, const char *);
void fprintf(int, const char *, ...);
void printf(const char *, ...);
char *gets(char *, int max);
uint strlen(const char *);
void *memset(void *, int, uint);
void *malloc(uint);
void free(void *);
int atoi(const char *);
int memcmp(const void *, const void *, uint);
void *memcpy(void *, const void *, uint);
int clone(void (*fn)(void *), void *arg, void *stack, int stack_size, int flags);
int getcwd(char *, int);
int dup3(int, int, int);
int getdents64(int, struct linux_dirent64 *, int);
int umount2(const char *, int);
int mount(const char *, const char *, const char *, unsigned long, const void *);
int shutdown(void);
void *brk(void *addr);
int gettimeofday(struct timeval *, struct timezone *);
int nanosleep(const struct timespec *, struct timespec *);
int waitpid(int pid, int *wstatus, int options);
int sched_yield(void);
long times(struct tms *);
int uname(struct utsname *);
void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);
int munmap(void *addr, size_t length);
int set_tid_address(int *tidptr);
int getuid(void);
int setuid(int uid);
int getgid(void);
int setgid(int gid);
int geteuid(void);
int getegid(void);
int setreuid(int ruid, int euid);
int setregid(int rgid, int egid);
int fcntl(int fd, int cmd, int arg);
int exit_group(int status);

#define O_RDONLY 0x000
#define O_WRONLY 0x001
#define O_RDWR 0x002
#define O_CREATE 0x40  // 修改为与测试程序一致
#define O_TRUNC 0x400
#define O_DIRECTORY 0x004
#define O_CLOEXEC 0x008

#define AT_FDCWD -100
#define DIRSIZ 260
