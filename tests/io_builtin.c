#include "cdm.h"

char text[32];
int a;
int b;
int sum;

int strcmp(char *s1, char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *s1 - *s2;
}


int main() {
    puts("Hi");
    printf("Type text: ");
    gets(text);
    printf("Echo: %s\n", text);

    printf("First number: ");
    scanf("%d", &a);
    printf("Second number: ");
    scanf("%d", &b);

    sum = a + b;
    printf("Sum: %d\n", sum);

    printf("Do you like cats?: ");
    gets(text);
    if (!strcmp(text, "Yes"))
        printf("Good");
    else 
        printf("Bad");
    return 0;
}
