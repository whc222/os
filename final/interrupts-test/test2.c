#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <ctype.h>

void die(const char *msg) {
    fputs(msg, stderr);
    exit(-1);
}

unsigned vis[1024], max_p;

void check() {
    printf("DEBUG: About to open /proc/interrupts\n");
    fflush(stdout);
    FILE *f = fopen("/proc/interrupts", "r");
    if (!f) {
        printf("DEBUG: fopen failed, f is NULL\n");
        fflush(stdout);
        die("fopen failed\n");
    }
    printf("DEBUG: Successfully opened /proc/interrupts\n");
    fflush(stdout);

    unsigned p = 0, inc = 0;
    char buf[1024];
    printf("DEBUG: Starting to read lines from /proc/interrupts\n");
    fflush(stdout);
    while (fgets(buf, sizeof(buf), f)) {
        printf("DEBUG: Read line: %s", buf);
        fflush(stdout);
        const char *s = buf;
        while (*s == ' ' && *s) {
            ++s;
        }
        if (!isdigit(*s)) {
            continue;
        }

        unsigned irq, cnt;
        if (sscanf(s, " %u: %u", &irq, &cnt) != 2) {
            die("parse error\n");
        }

        if (irq < p) {
            die("irq decreased\n");
        }
        for (; p < irq; ++p) {
            if (vis[p]) {
                die("count vanished\n");
            }
        }
        if (vis[irq] > cnt) {
            die("count decreased\n");
        } else if (vis[irq] < cnt) {
            inc = 1;
            vis[irq] = cnt;
        }
        ++p;
    }
    if (p == 0) {
        printf("DEBUG: No records found, p=0\n");
        fflush(stdout);
        die("no records\n");
    }
    printf("DEBUG: Found %u interrupt records\n", p);
    fflush(stdout);
    if (p < max_p) {
        die("maximum irq decreased\n");
    } else if (p > max_p) {
        max_p = p;
    }
    if (!inc) {
        printf("DEBUG: No interrupts incremented, inc=0\n");
        fflush(stdout);
        die("not changed\n");
    }
    printf("DEBUG: check() completed successfully\n");
    fflush(stdout);
    fclose(f);
}

int main() {
    printf("DEBUG: interrupts-test starting\n");
    fflush(stdout);
    puts("");
    printf("DEBUG: About to call first check()\n");
    fflush(stdout);
    check();
    printf("DEBUG: First check() completed, about to usleep(100000)\n");
    fflush(stdout);
    usleep(100000);
    printf("DEBUG: About to call second check()\n");
    fflush(stdout);
    check();
    printf("DEBUG: Second check() completed, about to usleep(100000)\n");
    fflush(stdout);
    usleep(100000);
    printf("DEBUG: About to call third check()\n");
    fflush(stdout);
    check();
    puts("interrupts-test: passed case 2");
    return 0;
}
