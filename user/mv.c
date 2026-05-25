#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 3) { printf("Usage: mv src dst\n"); exit(1); }
    if (renameat2(-100, argv[1], -100, argv[2], 0) < 0) { printf("mv: failed\n"); exit(1); }
    exit(0);
}
