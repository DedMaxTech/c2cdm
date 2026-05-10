#include "cdm.h"

int src[10] = {5, 1, 9, 3, 7, 2, 8, 6, 4, 0};
int dst[10];
char bytes[6] = {1, -2, 3, -4, 5, -6};

int result_sum = 0;
int result_xor = 0;
int result_chars = 0;

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

void copy_and_scale(int *from, int *to, int n, int k) {
    int i;
    for (i = 0; i < n; i++) {
        to[i] = from[i] * k + i;
    }
}

int sum_array(int *p, int n) {
    int i;
    int s = 0;
    for (i = 0; i < n; i++) {
        s = s + p[i];
    }
    return s;
}

int xor_array(int *p, int n) {
    int i;
    int x = 0;
    for (i = 0; i < n; i++) {
        x = x ^ p[i];
    }
    return x;
}

int sum_chars(char *p, int n) {
    int i;
    int s = 0;
    for (i = 0; i < n; i++) {
        s = s + p[i];
    }
    return s;
}

int main() {
    copy_and_scale(src, dst, 10, 3);

    result_sum = sum_array(dst, 10);
    result_xor = xor_array(dst, 10);
    result_chars = sum_chars(bytes, 6);

    puts("level2: arrays, pointers, signed char");
    printf("sum=%d\n", result_sum);
    printf("xor=%d\n", result_xor);
    printf("chars=%d\n", result_chars);
    printf("dst0=%d\n", dst[0]);
    printf("dst9=%d\n", dst[9]);
    report("level2 result", result_sum == 180 && result_xor == 18 && result_chars == -3 && dst[0] == 15 && dst[9] == 9);

    return 0;
}
