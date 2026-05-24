#include "types.h"
#include "user/user.h"
#include "fs/fcntl.h"

int main(int argc, char *argv[]) {
    if (argc != 3) { printf("Usage: mv src dst\n"); exit(1); }
    if (rename(argv[1], argv[2]) < 0) { printf("mv: failed\n"); exit(1); }
    exit(0);
}
