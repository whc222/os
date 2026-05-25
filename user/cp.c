#include "types.h"
#include "fs/stat.h"
#include "user/user.h"
#include "fs/fcntl.h"

int main(int argc, char *argv[]) {
    if (argc != 3) {
        printf("Usage: cp src dst\n");
        exit(1);
    }
    int fd_in = open(argv[1], O_RDONLY);
    if (fd_in < 0) { printf("cp: cannot open %s\n", argv[1]); exit(1); }
    int fd_out = open(argv[2], O_WRONLY | O_CREATE);
    if (fd_out < 0) { close(fd_in); printf("cp: cannot create %s\n", argv[2]); exit(1); }
    char buf[512];
    int n;
    while ((n = read(fd_in, buf, sizeof(buf))) > 0)
        write(fd_out, buf, n);
    close(fd_in);
    close(fd_out);
    exit(0);
}
