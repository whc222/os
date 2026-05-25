#include "types.h"
#include "fs/stat.h"
#include "user/user.h"
#include "fs/fcntl.h"

#define LEN 1024

int test_copy_file(const char *src, const char *dst) {
    int inf, outf;
    if (src == 0 || dst == 0) {
        printf("%s: illegal parameters\n", "test_copy_file");
        return 1;
    }
    inf = open(src, O_RDONLY);
    if (inf < 0) {
        printf("open %s error\n", src);
        return 2;
    }
    outf = open(dst, O_WRONLY | O_CREATE);
    if (outf < 0) {
        printf("open %s error\n", dst);
        close(inf);
        return 3;
    }
    int i;
    char buf[LEN];
    do {
        i = read(inf, buf, LEN);
        if (write(outf, buf, i) != i) {
            printf("test1: write error\n");
            close(inf);
            close(outf);
            return 4;
        }
    } while (i > 0);
    close(inf);
    close(outf);
    printf("test_copy_file(%s,%s): succeed\n", src, dst);
    return 0;
}

int main(int argc, char *argv[]) {
    printf("\n--------- test1: begin... -----------------\n");
    // cross-fs copy tests
    char *fnames[][2] = {
        {"/mnt/hello.c", "/hello.c"},
        {"/mnt/hello.c", "/hello2.c"},
        {"/hello.c", "/mnt/hello2.c"},
    };
    for (int i = 0; i < 3; i++)
        test_copy_file(fnames[i][0], fnames[i][1]);
    printf("----------- test1: finished -----------------\n");
    return 0;
}
