#define CDM_DISPLAY_BASE 0xe000
#define CDM_DISPLAY_BYTES 128
#define CDM_DISPLAY_WIDTH 32
#define CDM_DISPLAY_HEIGHT 32
#define CDM_DISPLAY_ROW_BYTES 4

#define CDM_SCANF_DATA 0xef00
#define CDM_SCANF_STROBE 0xef02
#define CDM_PRINTF_STROBE 0xef04
#define CDM_PRINTF_DATA 0xef06

int cdm_putchar(int ch);
int cdm_getchar(void);

int puts(char *text);
char *gets(char *dst);

int printf(char *format, ...);
int scanf(char *format, ...);

