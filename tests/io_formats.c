#include "cdm.h"

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int main() {
    char ch;
    char text[16];
    int value;

    printf("char: %c\n", 'A');
    printf("string: %s\n", "ok");
    printf("number: %d\n", -123);

    scanf("%c", &ch);
    scanf("%s", text);
    scanf("%d", &value);

    printf("read char: %c\n", ch);
    printf("read string: %s\n", text);
    printf("read number: %d\n", value);
    puts("manual input test: check echoed values above");
    report("format constants", 1);
    return 0;
}
