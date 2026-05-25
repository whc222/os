#include "types.h"
#include "fs/stat.h"
#include "user/user.h"
#include "fs/fcntl.h"

int test_cross_fs_copy(void) {
    printf("copy file across filesystems\n\n");
    int src_fd = open("hello.c", O_RDONLY);
    if (src_fd < 0) { printf("cannot open source hello.c\n"); return 1; }
    int dst_fd = open("/mnt/hello.c", O_WRONLY | O_CREATE);
    if (dst_fd < 0) { printf("cannot create /mnt/hello.c (did you mount?)\n"); close(src_fd); return 2; }
    char buf[512];
    int n;
    while ((n = read(src_fd, buf, sizeof(buf))) > 0) {
        if (write(dst_fd, buf, n) != n) { printf("write failed\n"); close(src_fd); close(dst_fd); return 3; }
    }
    close(src_fd);
    close(dst_fd);
    if (n < 0) { printf("read failed\n"); return 4; }
    printf("copy ok, verifying...\n");
    int fd = open("/mnt/hello.c", O_RDONLY);
    if (fd < 0) { printf("cannot open copy\n"); return 5; }
    char vbuf[256];
    int vn = read(fd, vbuf, sizeof(vbuf) - 1);
    if (vn < 0) { printf("read copy failed\n"); close(fd); return 6; }
    vbuf[vn] = '\0';
    close(fd);
    printf("file content: %s\n", vbuf);
    printf("test_cross_fs_copy: succeed\n");
    return 0;
}

int main(int argc, char *argv[]) {
    printf("\n--------- test2: begin... -----------------\n");
    int r = test_cross_fs_copy();
    printf("--------- test2: finished (%d) -----------------\n", r);
    return r;
}
