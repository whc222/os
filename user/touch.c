#include "types.h"
#include "user/user.h"
#include "fs/fcntl.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: touch file\n"); exit(1); }
    int fd = open(argv[1], O_WRONLY | O_CREATE);
    if (fd < 0) { printf("touch: failed\n"); exit(1); }
    close(fd);
    exit(0);
}
