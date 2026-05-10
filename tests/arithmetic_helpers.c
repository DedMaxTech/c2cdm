#include "cdm.h"

void report(char *name, int ok) {
    printf(name);
    if (ok) {
        printf(": PASS\n");
    } else {
        printf(": FAIL\n");
    }
}

int main() {
    int ok;

    puts("Arithmetic helpers test");

    ok = 1;
    if (7 * 6 != 42) ok = 0;
    if (-7 * 6 != -42) ok = 0;
    if (3 * 100 != 300) ok = 0;
    if (100 * 3 != 300) ok = 0;
    report("mul", ok);

    ok = 1;
    if (100 / 7 != 14) ok = 0;
    if (5 / 9 != 0) ok = 0;
    if (123 / 1 != 123) ok = 0;
    if (-100 / 7 != -14) ok = 0;
    if (100 / -7 != -14) ok = 0;
    if (-100 / -7 != 14) ok = 0;
    report("div", ok);

    ok = 1;
    if (100 % 7 != 2) ok = 0;
    if (5 % 9 != 5) ok = 0;
    if (123 % 1 != 0) ok = 0;
    if (-100 % 7 != -2) ok = 0;
    if (100 % -7 != 2) ok = 0;
    if (-100 % -7 != -2) ok = 0;
    report("mod", ok);

    puts("Arithmetic helpers done");
    return 0;
}
