#include <conio.h>
#include <string.h>
#include "publisher/standard_display.h"

#ifdef S64_INDEPENDENT_PUBLISHER
#include <mouse.h>
#endif

/* Whole server reply: 80 characters plus the terminator. Rows below split
 * that text into the 39 visible columns of the 40-column grid. */
static char status[81];

#ifdef S64_INDEPENDENT_PUBLISHER
typedef struct {
    uint8_t row, left, right, key;
} Button;

/* Six wrapped filenames plus four navigation buttons on the remote page. */
static Button buttons[16];
static uint8_t button_count, mouse_ready, mouse_down, mouse_visible;

void s64_publish_mouse_start(void)
{
    mouse_ready = mouse_install(&mouse_def_callbacks, (void*)mouse_static_stddrv)
        == MOUSE_ERR_OK;
}

void s64_publish_mouse_stop(void)
{
    if (mouse_ready) (void)mouse_uninstall();
}

void s64_publish_screen(void)
{
    button_count = 0u;
    /* Re-arm only after a release observed on this screen. A press carried
     * through a DOS/network operation cannot activate a newly drawn button. */
    mouse_down = MOUSE_BTN_LEFT;
    clrscr();
}

static void add_button(uint8_t column, uint8_t row, uint8_t key)
{
    Button* button;
    if (button_count == sizeof(buttons) / sizeof(buttons[0])) return;
    button = &buttons[button_count++];
    button->left = column;
    button->right = wherex();
    button->row = row;
    button->key = key;
}

void s64_publish_button(uint8_t column, uint8_t row, uint8_t key, const char* label)
{
    gotoxy(column, row);
    revers(1u);
    cputs(label);
    revers(0u);
    add_button(column, row, key);
}

void s64_publish_file_button(uint8_t row, uint8_t key, const char* name)
{
    uint8_t remaining = 35u;
    gotoxy(0u, row);
    revers(1u);
    cputc('[');
    cputc(key);
    cputs("] ");
    while (*name && remaining--) cputc(*name++);
    revers(0u);
    add_button(0u, row, key);
    if (*name) s64_publish_button(4u, row + 1u, key, name);
}

void s64_publish_page_buttons(uint8_t previous, uint8_t next)
{
    s64_publish_button(0u, 17u, '7', "[7] TYPE NAME");
    if (previous) s64_publish_button(15u, 17u, '8', "[8] PREV");
    if (next) s64_publish_button(25u, 17u, '9', "[9] NEXT");
    s64_publish_button(0u, 19u, '0', "[0] BACK");
}

uint8_t s64_publish_key(void)
{
    struct mouse_info info;
    uint8_t down, i, row, column;
    if (!mouse_ready) return cgetc();
    for (;;) {
        if (kbhit()) return cgetc();
        mouse_info(&info);
        down = info.buttons & MOUSE_BTN_LEFT;
        /* The cc65 driver starts at the centre of the 320x200 text area. */
        if (!mouse_visible && (down || info.pos.x != 159 || info.pos.y != 99)) {
            mouse_show();
            mouse_visible = 1u;
        }
        if (down && !mouse_down) {
            mouse_down = down;
            column = (uint16_t)info.pos.x >> 3;
            row = (uint8_t)info.pos.y >> 3;
            for (i = 0u; i < button_count; ++i) {
                if (buttons[i].row == row && buttons[i].left <= column
                    && column < buttons[i].right) return buttons[i].key;
            }
        }
        mouse_down = down;
    }
}
#endif

/* Rewriting the whole buffer keeps short messages clear of anything an older,
 * longer message left behind, so the screen never shows stale letters. */
void s64_publish_message(const char* text)
{
    memset(status, 0, sizeof(status));
    strncpy(status, text, sizeof(status) - 1u);
    status[sizeof(status) - 1u] = 0;
}

/* One row of the grid, at most `maximum` characters, stopping at the text
 * NUL. This is the shared drawing step: the menu rows and the status rows
 * below go through it. */
void s64_publish_put(uint8_t row, const char* text, uint8_t maximum)
{
    gotoxy(0u, row);
    while (*text && maximum--) cputc(*text++);
}

/* Three fixed 39-character windows: every offset stays inside the stored
 * reply, and a short message stops at its own NUL, so no adjacent memory
 * reaches the screen and the rows after the text stay clear. */
void s64_publish_draw(uint8_t first_row)
{
    s64_publish_put(first_row, status, 39u);
    s64_publish_put((uint8_t)(first_row + 1u), status + 39u, 39u);
    s64_publish_put((uint8_t)(first_row + 2u), status + 78u, 39u);
}
