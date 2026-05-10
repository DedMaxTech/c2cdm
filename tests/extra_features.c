#include "cdm.h"

int g_a = 1, g_b = 2, g_c = 3;
char msg[] = "ok";
int data[4] = {1, 2, 3, 4};
int sink = 0;

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int main() {
    int i = 0, acc = 0;
    char ch = -1;
    int *p = data;

    for (int k = 0; k < 4; k++) {
        if (k == 2) continue;
        acc += p[k];
        if (k == 3) break;
    }

    acc += ++i;
    acc += i++;
    acc += ch;

    sink = ((msg[0] == 'o') && !(g_a == 0)) || (g_b == 5);
    g_c <<= 1;
    g_c >>= 1;

    puts("extra_features: inc, compound, break, continue");
    printf("acc=%d\n", acc);
    printf("sink=%d\n", sink);
    printf("g_c=%d\n", g_c);
    printf("msg0=%c\n", msg[0]);
    report("extra result", acc == 8 && sink == 1 && g_c == 3 && msg[0] == 'o');

    return acc + sink + g_c;
}
