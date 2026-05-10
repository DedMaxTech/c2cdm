#include "cdm.h"

int result = 0;

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int main() {
    int nums[] = {4, 5, 6};
    char text[] = "abc";
    int i = 0;
    int sum = 0;

    while (i < 3) {
        sum += nums[i];
        sum += text[i];
        i++;
    }

    result = sum;
    puts("local_arrays: stack arrays and strings");
    printf("sum=%d\n", sum);
    printf("text=%s\n", text);
    printf("nums1=%d\n", nums[1]);
    report("local arrays result", sum == 309 && text[0] == 'a' && text[2] == 'c' && nums[1] == 5);
    return sum;
}
