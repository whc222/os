#include "types.h"
#include "user/user.h"

int main(void) {
    char buf[512];
    if (getcwd(buf, sizeof(buf)) < 0) { printf("pwd: failed\n"); exit(1); }
    printf("%s\n", buf);
    exit(0);
}
