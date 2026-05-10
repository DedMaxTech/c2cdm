#include "cdm.h"

int primes[20];
int sorted[20];
int count = 0;
int checksum = 0;
int min_value = 0;
int max_value = 0;

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int is_prime(int n) {
    int i;

    if (n < 2) {
        return 0;
    }

    i = 2;
    while (i * i <= n) {
        if ((n % i) == 0) {
            return 0;
        }
        i++;
    }

    return 1;
}

void fill_primes(int *out, int n) {
    int num = 2;
    int k = 0;

    while (k < n) {
        if (is_prime(num)) {
            out[k] = num;
            k++;
        }
        num++;
    }
}

void copy_array(int *a, int *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        b[i] = a[i];
    }
}

void bubble_sort(int *a, int n) {
    int i;
    int j;
    int t;

    for (i = 0; i < n; i++) {
        for (j = 0; j + 1 < n - i; j++) {
            if (a[j] > a[j + 1]) {
                t = a[j];
                a[j] = a[j + 1];
                a[j + 1] = t;
            }
        }
    }
}

int make_checksum(int *a, int n) {
    int i;
    int s = 0;

    for (i = 0; i < n; i++) {
        s = s + a[i] * (i + 1);
        s = s ^ (a[i] << 1);
        s = s ^ (a[i] >> 1);
    }

    return s;
}

int main() {
    fill_primes(primes, 20);
    copy_array(primes, sorted, 20);
    bubble_sort(sorted, 20);

    count = 20;
    checksum = make_checksum(sorted, 20);
    min_value = sorted[0];
    max_value = sorted[19];

    puts("level3: functions, recursion-like calls, sort");
    printf("count=%d\n", count);
    printf("min=%d\n", min_value);
    printf("max=%d\n", max_value);
    printf("checksum=%d\n", checksum);
    printf("p10=%d\n", sorted[10]);
    report("level3 result", count == 20 && min_value == 2 && max_value == 71 && checksum == 9295 && sorted[10] == 31);

    return 0;
}
