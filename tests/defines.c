#include "cdm.h"

#define BASE_VALUE 7
#define SCALE_VALUE 3
#define MESSAGE_TEXT "defines: object-like constants"

void report(char *name, int ok) {
    printf("%s: ", name);
    if (ok) puts("PASS");
    else puts("FAIL");
}

int main() {
    int result = BASE_VALUE * SCALE_VALUE + 1;

    puts(MESSAGE_TEXT);
    printf("base=%d\n", BASE_VALUE);
    printf("scale=%d\n", SCALE_VALUE);
    printf("result=%d\n", result);
    report("defines result", result == 22);

    return 0;
}
