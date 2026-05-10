#include "cdm.h"

int g_sum = 0;
int g_mix = 0;
int g_flag = 0;
char g_char_a = 0;
char g_char_b = 0;
int g_table[8];

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int calc(int a, int b, int c) {
    int x = a + b * c;
    int y = (a + b) * c;
    int z = x - y;

    x = x ^ 0x55;
    y = y & 0x7F;
    z = z | 0x10;

    return x + y - z;
}

int main() {
    int i = 0;
    int acc = 0;

    g_char_a = 120;
    g_char_b = -5;

    while (i < 8) {
        g_table[i] = calc(i, i + 1, 3);
        acc = acc + g_table[i];
        i++;
    }

    g_sum = acc;
    g_mix = (g_char_a + g_char_b) * 2;

    if ((g_sum & 1) == 0) {
        g_flag = 111;
    } else {
        g_flag = 222;
    }

    puts("level1: arithmetic, chars, globals");
    printf("sum=%d\n", g_sum);
    printf("mix=%d\n", g_mix);
    printf("flag=%d\n", g_flag);
    printf("table0=%d\n", g_table[0]);
    printf("table7=%d\n", g_table[7]);
    report("level1 result", g_sum == 872 && g_mix == 230 && g_flag == 111 && g_table[0] == 73 && g_table[7] == 133);

    return 0;
}
