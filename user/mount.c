#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 3) { printf("Usage: mount dev dir\n"); exit(1); }
    if (mount(argv[1], argv[2], "ext4", 0, 0) < 0) { printf("mount: failed\n"); exit(1); }
    exit(0);
}
