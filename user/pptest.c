// test_ppoll.c - 适度复杂的ppoll测试
#include <types.h>
#include <fs/stat.h>
#include "user/user.h"

void test_basic_ppoll() {
    printf("=== Test 1: Basic ppoll with files ===\n");
    
    // 创建测试文件
    int fd = openat(AT_FDCWD, "poll_test.txt", O_WRONLY | O_CREATE | O_TRUNC, 0644);
    if (fd < 0) {
        printf("FAILED: Cannot create poll_test.txt\n");
        return;
    }
    write(fd, "test data for polling\n", 22);
    close(fd);
    
    // 打开文件进行polling
    int read_fd = openat(AT_FDCWD, "poll_test.txt", O_RDONLY, 0);
    int write_fd = openat(AT_FDCWD, "poll_output.txt", O_WRONLY | O_CREATE | O_TRUNC, 0644);
    
    if (read_fd < 0 || write_fd < 0) {
        printf("FAILED: Cannot open files for polling\n");
        return;
    }
    
    struct pollfd fds[2];
    fds[0].fd = read_fd;
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    
    fds[1].fd = write_fd;
    fds[1].events = POLLOUT;
    fds[1].revents = 0;
    
    printf("Polling 2 file descriptors...\n");
    int result = ppoll(fds, 2, NULL, NULL);
    printf("ppoll result: %d\n", result);
    
    for (int i = 0; i < 2; i++) {
        printf("fd[%d]: fd=%d, events=0x%x, revents=0x%x\n", 
               i, fds[i].fd, fds[i].events, fds[i].revents);
        
        if (fds[i].revents & POLLIN) {
            printf("  -> Ready for reading\n");
        }
        if (fds[i].revents & POLLOUT) {
            printf("  -> Ready for writing\n");
        }
        if (fds[i].revents & POLLNVAL) {
            printf("  -> Invalid fd\n");
        }
    }
    
    close(read_fd);
    close(write_fd);
    printf("\n");
}

void test_ppoll_timeout() {
    printf("=== Test 2: ppoll with timeout ===\n");
    
    struct pollfd fds[1];
    fds[0].fd = 0;  // stdin
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    
    struct timespec timeout;
    timeout.tv_sec = 2;  // 2秒超时
    timeout.tv_nsec = 0;
    
    printf("Polling stdin with 2 second timeout...\n");
    printf("(This should timeout unless you type something quickly)\n");
    
    int result = ppoll(fds, 1, &timeout, NULL);
    printf("ppoll timeout result: %d\n", result);
    
    if (result == 0) {
        printf("SUCCESS: Timeout occurred as expected\n");
    } else if (result > 0) {
        printf("Input available on stdin\n");
        if (fds[0].revents & POLLIN) {
            printf("stdin is ready for reading\n");
        }
    } else {
        printf("ppoll error\n");
    }
    printf("\n");
}

void test_ppoll_invalid_fd() {
    printf("=== Test 3: ppoll with invalid fd ===\n");
    
    struct pollfd fds[2];
    fds[0].fd = -1;  // 无效fd
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    
    fds[1].fd = 999;  // 另一个无效fd
    fds[1].events = POLLOUT;
    fds[1].revents = 0;
    
    printf("Polling invalid file descriptors...\n");
    int result = ppoll(fds, 2, NULL, NULL);
    printf("ppoll invalid fd result: %d\n", result);
    
    for (int i = 0; i < 2; i++) {
        printf("fd[%d]: fd=%d, revents=0x%x\n", i, fds[i].fd, fds[i].revents);
        if (fds[i].revents & POLLNVAL) {
            printf("  -> Correctly marked as invalid\n");
        }
    }
    printf("\n");
}

void test_ppoll_zero_timeout() {
    printf("=== Test 4: ppoll with zero timeout ===\n");
    
    // 创建一个文件用于测试
    int fd = openat(AT_FDCWD, "zero_timeout_test.txt", O_WRONLY | O_CREATE | O_TRUNC, 0644);
    if (fd >= 0) {
        write(fd, "data", 4);
        close(fd);
    }
    
    fd = openat(AT_FDCWD, "zero_timeout_test.txt", O_RDONLY, 0);
    if (fd < 0) {
        printf("FAILED: Cannot open test file\n");
        return;
    }
    
    struct pollfd fds[1];
    fds[0].fd = fd;
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    
    struct timespec timeout;
    timeout.tv_sec = 0;
    timeout.tv_nsec = 0;
    
    printf("Polling with zero timeout (should return immediately)...\n");
    int result = ppoll(fds, 1, &timeout, NULL);
    printf("ppoll zero timeout result: %d\n", result);
    
    if (fds[0].revents & POLLIN) {
        printf("File is ready for reading (expected)\n");
    }
    
    close(fd);
    printf("\n");
}

int main() {
    printf("Testing ppoll implementation...\n\n");
    
    test_basic_ppoll();
    test_ppoll_timeout();
    test_ppoll_invalid_fd();
    test_ppoll_zero_timeout();
    
    printf("ppoll tests completed.\n");
    return 0;
}