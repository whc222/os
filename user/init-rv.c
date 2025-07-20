// init: The initial user-level program

#include "types.h"
#include "fs/stat.h"
#include "lock/lock.h"
#include "user/user.h"
#include "fs/fcntl.h"

#define CONSOLE 1

char *argv[] = {"sh", 0};
char *argv2[] = {"", 0};

char basic_path_musl[] = "/musl/basic/";
char basic_path_glibc[] = "/glibc/basic/";
char bb_path_musl[] = "/musl/";
char *bb_testcode[10] = {"busybox", "sh", "busybox_testcode.sh", NULL};

// char *basic_name[] = {"pipe"};

char *basic_name[] = {"brk",          "chdir",  "clone",  "close",  "dup",      "dup2",   "execve",
                      "exit",         "fork",   "fstat",  "getcwd", "getdents", "getpid", "getppid",
                      "gettimeofday", "mkdir_", "mount",  "open",   "openat",   "pipe",   "read",
                      "sleep",        "times",  "umount", "uname",  "unlink",   "wait",   "waitpid",
                      "write",        "yield",  "mmap",   "munmap"};

// char *basic_name[] = {"fork", "pipe", "wait", "waitpid", "yield"};

int main() {
    int pid;

    if (openat(AT_FDCWD, "console", O_RDWR, 0600) < 0) {
        mknod("console", CONSOLE, 0);
        openat(AT_FDCWD, "console", O_RDWR, 0600);
    }
    dup(0);  // stdout
    dup(0);  // stderr
    // int basic_testcases = 32;

    // printf("before chdir basic-glibc\n");
    // chdir(basic_path_glibc);
    // printf("after chdir basic-glibc\n");
    // printf("#### OS COMP TEST GROUP START basic-glibc ####\n");
    // for (int i = 0; i < basic_testcases; i++) {
    //     pid = fork();
    //     if (pid < 0) {
    //         printf("init: fork failed\n");
    //         exit(1);
    //     }
    //     if (pid == 0) {
    //         exec(basic_name[i], argv2);
    //         exit(1);
    //     }
    //     wait(0);
    // }
    // printf("#### OS COMP TEST GROUP END basic-glibc ####\n");

    // chdir(basic_path_musl);
    // printf("#### OS COMP TEST GROUP START basic-musl ####\n");
    // for (int i = 0; i < basic_testcases; i++) {
    //     pid = fork();
    //     if (pid < 0) {
    //         printf("init: fork failed\n");
    //         exit(1);
    //     }
    //     if (pid == 0) {
    //         exec(basic_name[i], argv2);
    //         exit(1);
    //     }
    //     wait(0);
    // }
    // printf("#### OS COMP TEST GROUP END basic-musl ####\n");

    printf("before chdir busybox\n");
    chdir(bb_path_musl);
    printf("after chdir busybox\n");
    pid = fork();
    if (pid < 0) {
      printf("init: fork failed\n");
      exit(1);
    }
    if(pid == 0) {
        execve("busybox", bb_testcode, NULL);
        printf("init: exec busybox_testcode failed\n");
        exit(1);
    }
    wait(0);

    printf("All tests completed, shutting down system...\n");
    shutdown();
    return 0;
}
