#include "types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: readlink path\n"); exit(1); }
    char buf[256];
    int n = readlinkat(-100, argv[1], buf, sizeof(buf) - 1);
    if (n < 0) { printf("readlink: failed\n"); exit(1); }
    buf[n] = '\0';
    printf("%s\n", buf);
    exit(0);
}
