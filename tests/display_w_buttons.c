#include "cdm.h"

int main() {
    int *addr = 0xe000;
    int *button = 0xef00;
    puts("init");

    for (int i = 0; i < 64; i++) {
        if (i & 8) *addr = 0xf0f0;
        else *addr = 0x0f0f;
        addr++;
    }
    puts("board drawn");
    while (1) {
        int code = *button;

        if (code) {
            code--;

            int r = code >> 2;
            int c = (code & 3) << 1;

            if (r & 1) c++;

            int *p = 0xe000;
            p += r << 3;

            if (c & 4) p++;

            c &= 3;

            int m = 0x6000;

            while (c) {
                m >>= 4;
                c--;
            }

            p[2] ^= m;
            p[4] ^= m;
            
            printf("btn %d\n", code);
            while (*button) {
            }
        }
    }

    return 0;
}