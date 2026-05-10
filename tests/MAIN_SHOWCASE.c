#include "cdm.h"

#define TITLE "=== CdM-16 compiler showcase ==="
#define MAX_N 32
#define PRIME_COUNT 10

int nums[MAX_N];
int primes[PRIME_COUNT];
char word[] = "cdm";
int global_score = 0;

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int factorial(int n) {
    if (n <= 1) return 1;
    return n * factorial(n - 1);
}

int sum_array(int *p, int n) {
    int i;
    int s = 0;
    for (i = 0; i < n; i++) {
        s += p[i];
    }
    return s;
}

int is_sorted(int *p, int n) {
    int i;

    for (i = 1; i < n; i++) {
        if (p[i - 1] > p[i]) {
            return 0;
        }
    }
    return 1;
}

void print_array(char *name, int *p, int n) {
    int i;

    printf("%s: ", name);
    for (i = 0; i < n; i++) {
        printf("%d", p[i]);
        if (i + 1 < n) {
            printf(", ");
        }
    }
    printf("\n");
}

int read_count() {
    int n;

    printf("Enter array lenth: ");
    scanf("%d", &n);
    if (n < 1) {
        puts("Too small, using 1.");
        n = 1;
    }
    if (n > MAX_N) {
        printf("Too many, using %d.\n", MAX_N);
        n = MAX_N;
    }
    return n;
}

void reverse(int *p, int n) {
    int i = 0;
    int j = n - 1;
    while (i < j) {
        int t = p[i];
        p[i] = p[j];
        p[j] = t;
        i++;
        j--;
    }
}

void read_array(int *p, int n) {
    int i;

    puts("Enter numbers. Press Enter after each number.");
    for (i = 0; i < n; i++) {
        printf("nums[%d] = ", i);
        scanf("%d", &p[i]);
    }
}

void sort_array(int *p, int n) {
    int i;
    int j;

    for (i = 0; i < n - 1; i++) {
        for (j = 0; j < n - i - 1; j++) {
            if (p[j] > p[j + 1]) {
                int t = p[j];
                p[j] = p[j + 1];
                p[j + 1] = t;
            }
        }
    }
}

int mix_ops(int a, int b, int c) {
    int x = a * b + c;
    int y = x / 3;
    int z = x % 5;
    return (y << 2) ^ (z | 0x12);
}

int is_prime(int x) {
    int d;

    if (x < 2) {
        return 0;
    }
    for (d = 2; d * d <= x; d++) {
        if (x % d == 0) {
            return 0;
        }
    }
    return 1;
}

void first_primes(int *out, int n) {
    int value = 2;
    int found = 0;

    while (found < n) {
        if (is_prime(value)) {
            out[found] = value;
            found++;
        }
        value++;
    }
}

int main() {
    int sum;
    int sorted_sum;
    int fact;
    int mix;
    int ok;
    int *p;
    char signed_char = -2;
    int count;
    int pointer_index;

    puts(TITLE);

    count = read_count();
    read_array(nums, count);
    print_array("input nums", nums, count);

    sum = sum_array(nums, count);
    fact = factorial(5);
    mix = mix_ops(7, 6, 5);

    printf("sum(nums)=%d\n", sum);
    printf("fact(5)=%d\n", fact);
    printf("mix()=%d\n", mix);

    reverse(nums, count);
    print_array("reversed nums", nums, count);

    sort_array(nums, count);
    sorted_sum = sum_array(nums, count);
    print_array("sorted nums", nums, count);

    pointer_index = 0;
    if (count > 2) {
        pointer_index = 2;
    }
    p = nums;
    p += pointer_index;
    printf("pointer p[0]=%d\n", p[0]);

    printf("computing primes...\n");
    first_primes(primes, PRIME_COUNT);
    print_array("first 10 primes", primes, PRIME_COUNT);

    word[0]++;
    printf("word=%s\n", word);
    printf("signed char=%d\n", signed_char);

    global_score = sum + sorted_sum + fact + mix + primes[9] + p[0] + signed_char;
    printf("score=%d\n", global_score);

    ok = sorted_sum == sum;
    ok = ok && is_sorted(nums, count);
    ok = ok && fact == 120;
    ok = ok && mix == 46;
    ok = ok && primes[0] == 2;
    ok = ok && primes[1] == 3;
    ok = ok && primes[2] == 5;
    ok = ok && primes[3] == 7;
    ok = ok && primes[4] == 11;
    ok = ok && primes[5] == 13;
    ok = ok && primes[6] == 17;
    ok = ok && primes[7] == 19;
    ok = ok && primes[8] == 23;
    ok = ok && primes[9] == 29;
    ok = ok && word[0] == 'd';
    ok = ok && signed_char == -2;
    ok = ok && global_score == sum + sorted_sum + fact + mix + primes[9] + p[0] + signed_char;

    report("showcase result", ok);
    return 0;
}
