#include "cdm.h"


int count = 0;
int primes[60];

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int is_prime(int n) {
    if (n < 2) return 0;
    for (int i = 2; i * i <= n; i++) {
        if (n % i == 0) return 0;
    }
    return 1;
}

int main() {
    int num = 2;
    puts("simple_primes: first 60 primes");

    while (count < 60) {
        if (is_prime(num)) {
            printf("%d\n", num);
            primes[count] = num;
            count++;
        }
        num++;
    }

    printf("last=%d\n", primes[59]);
    report("simple primes result", count == 60 && primes[0] == 2 && primes[59] == 281);

    return 0;
}
