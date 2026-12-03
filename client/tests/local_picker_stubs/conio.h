#ifndef SEE64YOU_LOCAL_PICKER_CONIO_TEST_H
#define SEE64YOU_LOCAL_PICKER_CONIO_TEST_H
#define CH_STOP 3u
unsigned char kbhit(void);
unsigned char cgetc(void);
void clrscr(void);
void cputs(const char* text);
void cputc(char c);
void gotoxy(unsigned char x, unsigned char y);
unsigned char wherex(void);
void revers(unsigned char enabled);
#endif
