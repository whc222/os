#include "types.h"
#include "user/user.h"
#include "fs/fcntl.h"

int main(int argc, char *argv[]) {
    if (argc < 2) { printf("Usage: touch file...\n"); exit(1); }
    for (int i = 1; i < argc; i++) {
        int fd = openat(-100, argv[i], O_WRONLY | O_CREATE, 0666);
        if (fd < 0) { printf("touch: %s failed\n", argv[i]); exit(1); }
        close(fd);
    }
    exit(0);
}
