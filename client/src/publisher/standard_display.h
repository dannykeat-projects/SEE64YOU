#ifndef SEE64YOU_STANDARD_DISPLAY_H
#define SEE64YOU_STANDARD_DISPLAY_H

#include <stdint.h>

/* Publisher status text and its rows on the 40x25 grid. A server reply can
 * store 80 characters, which three 39-column rows carry in full; short
 * messages keep their own row and the rows behind them stay clear. No row
 * reads past the stored terminating NUL. */
void s64_publish_put(uint8_t row, const char* text, uint8_t maximum);
void s64_publish_message(const char* text);
void s64_publish_draw(uint8_t first_row);

void s64_publish_mouse_start(void);
void s64_publish_mouse_stop(void);
void s64_publish_screen(void);
void s64_publish_button(uint8_t column, uint8_t row, uint8_t key, const char* label);
void s64_publish_file_button(uint8_t row, uint8_t key, const char* name);
void s64_publish_page_buttons(uint8_t previous, uint8_t next);
uint8_t s64_publish_key(void);

#endif
