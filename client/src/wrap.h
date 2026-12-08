#ifndef SEE64YOU_WRAP_H
#define SEE64YOU_WRAP_H

#include <string.h>

#define S64_WRAP_COLUMNS 40u
#define S64_WRAP_ROWS 23u
#define S64_WRAP_ANCHOR 19u
#define S64_WRAP_RESUME_ROW 13u

/* The renderer records the last complete viewport. Append can reuse rows
 * whose lookahead ended before the oldest newly appended byte. */
extern unsigned int s64_wrap_rows[S64_WRAP_ROWS];
extern unsigned int s64_wrap_cache_length;
extern const S64Editor* s64_wrap_cache_owner;
void s64_wrap_shift_rows(void);

#ifdef S64_NATIVE_WRAP_SCAN
unsigned char __fastcall__ s64_wrap_width(const unsigned char* row, unsigned char count);
#else
#ifdef __CC65__
/* Keep this repeated row scan off cc65's software stack. */
#pragma register-vars (push, on)
#endif
/* Input includes one lookahead byte so a word exactly at the edge fits. */
static unsigned char s64_wrap_width(register const unsigned char* row, unsigned char count)
{
    register unsigned char width = count > S64_WRAP_COLUMNS ? S64_WRAP_COLUMNS : count;
    const unsigned char* newline = memchr(row, '\n', width);
    register unsigned char split;

    if (newline != 0) return (unsigned char)(newline - row);
    if (count == width || row[width] == '\n' || row[width] == ' ') return width;
    if (memchr(row, ' ', width) == 0) return width;
    split = width;
    while (split != 0u) {
        --split;
        if (row[split] == ' ') return (unsigned char)(split + 1u);
    }
    return width;
}
#ifdef __CC65__
#pragma register-vars (pop)
#endif
#endif

#endif
