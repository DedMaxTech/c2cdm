
int main() {
    int *addr;
    puts("init");
    
    while (1) {
        addr = 0xe000;
        for (int i=0;i<64; i++) {
            if (i&8) *addr = 0xf0f0;
            else *addr = 0x0f0f;
            addr++;
        }
        puts("redraw");

        addr = 0xe000;
        for (int i=0;i<64; i++) {
            if (i&8) *addr = 0x0f0f;
            else *addr = 0xf0f0;
            addr++;
        }
        puts("redraw");
    }
    return 0;
}