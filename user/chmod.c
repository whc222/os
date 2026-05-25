#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 3) { printf("Usage: chmod mode file\n"); exit(1); }
    if (fchmodat(-100, argv[2], atoi(argv[1]), 0) < 0) { printf("chmod: failed\n"); exit(1); }
    exit(0);
}
