#include "types.h"
#include "fs/stat.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: stat file\n"); exit(1); }
    struct kstat st;
    if (stat(argv[1], &st) < 0) { printf("stat: failed\n"); exit(1); }
    printf("dev:%d ino:%d mode:%d nlink:%d size:%d\n",
           st.st_dev, st.st_ino, st.st_mode, st.st_nlink, st.st_size);
    exit(0);
}
