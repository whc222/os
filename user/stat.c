#include "types.h"
#include "fs/stat.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) { printf("Usage: stat file\n"); exit(1); }
    struct stat st;
    if (stat(argv[1], &st) < 0) { printf("stat: failed\n"); exit(1); }
    printf("dev:%d ino:%d mode:%d nlink:%d size:%d\n",
           st.dev, st.ino, st.mode, st.nlink, st.size);
    exit(0);
}
