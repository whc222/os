#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc < 3) { printf("Usage: mount dev dir [fstype]\n"); exit(1); }
    const char *fstype = (argc > 3) ? argv[3] : "ext4";
    if (mount(argv[1], argv[2], fstype, 0, 0) < 0) { printf("mount: failed\n"); exit(1); }
    exit(0);
}
