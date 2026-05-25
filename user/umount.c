#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: umount dir\n"); exit(1); }
    if (umount2(argv[1], 0) < 0) { printf("umount: failed\n"); exit(1); }
    exit(0);
}
