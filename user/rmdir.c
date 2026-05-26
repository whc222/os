#include "types.h"
#include "fs/fcntl.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: rmdir dir\n"); exit(1); }
    if (unlinkat(-100, argv[1], AT_REMOVEDIR) < 0) { printf("rmdir: failed\n"); exit(1); }
    exit(0);
}
