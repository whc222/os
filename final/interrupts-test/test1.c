#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>

void die(const char *msg) {
    fputs(msg, stderr);
    exit(-1);
}

void check_read() {
    printf("DEBUG: About to open /proc/interrupts for reading\n");
    fflush(stdout);
    int fd = open("/proc/interrupts", O_RDONLY);
    if (fd < 0) {
        printf("DEBUG: open for reading failed, fd=%d\n", fd);
        fflush(stdout);
        die("open failed\n");
    }
    printf("DEBUG: Successfully opened /proc/interrupts for reading, fd=%d\n", fd);
    fflush(stdout);
    close(fd);
    printf("DEBUG: Closed file descriptor\n");
    fflush(stdout);
}

void check_write() {
    printf("DEBUG: About to open /proc/interrupts for writing\n");
    fflush(stdout);
    int fd = open("/proc/interrupts", O_WRONLY);
    if (fd >= 0) {
        printf("DEBUG: Opened /proc/interrupts for writing, fd=%d (this should not succeed)\n", fd);
        fflush(stdout);
        int n = write(fd, "a", 1);
        if (n == 1) {
            die("write succeeded\n");
        }
        printf("DEBUG: Write returned %d (expected failure)\n", n);
        fflush(stdout);
        close(fd);
    } else {
        printf("DEBUG: Open for writing failed as expected, fd=%d\n", fd);
        fflush(stdout);
    }
}

int main() {
    printf("DEBUG: interrupts-test-1 starting\n");
    fflush(stdout);
    
    printf("DEBUG: About to call check_read()\n");
    fflush(stdout);
    check_read();
    
    printf("DEBUG: About to call check_write()\n");
    fflush(stdout);
    check_write();
    
    printf("DEBUG: About to try remove(/proc/interrupts)\n");
    fflush(stdout);
    if (remove("/proc/interrupts") == 0) {
        die("remove succeeded\n");
    }
    printf("DEBUG: remove() failed as expected\n");
    fflush(stdout);
    
    printf("DEBUG: About to try rename(/proc/interrupts, /proc/interrupts2)\n");
    fflush(stdout);
    if (rename("/proc/interrupts", "/proc/interrupts2") == 0) {
        die("rename succeeded\n");
    }
    printf("DEBUG: rename() failed as expected\n");
    fflush(stdout);
    
    puts("interrupts-test: passed case 1");
    return 0;
}
