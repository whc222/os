#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 3) { printf("Usage: mknod name major minor\n"); exit(1); }
    if (mknod(argv[1], atoi(argv[2]), atoi(argv[3])) < 0) { printf("mknod: failed\n"); exit(1); }
    exit(0);
}
