#include <conio.h>
#include <string.h>
#include "publisher/local_picker.h"
#include "publisher/standard_display.h"
#include "publisher/standard_publish_names.h"
#include "platform/dos_dir.h"
#include "charset.h"

#define PICKER_ROWS 6u
#define PICKER_SCAN_LIMIT 1024u

/* Static to avoid the small C64 software stack. One page only. */
static char names[PICKER_ROWS][S64_DOS_DIR_NAME_CAPACITY];
static uint8_t count, more, page, cancelled;

static uint8_t is_source(const char* name)
{
    return s64_publish_source_kind(name) != 0u;
}

typedef struct {
    uint16_t scanned;
    uint16_t eligible;
} PickerScan;

static uint8_t on_directory_entry(const S64DosDirEntry* entry, void* context)
{
    PickerScan* scan = (PickerScan*)context;

    if (kbhit() && cgetc() == CH_STOP) { cancelled = 1u; return 0u; }
    if (scan->scanned == PICKER_SCAN_LIMIT) return 0u;
    ++scan->scanned;
    if ((entry->attributes & 0x1Eu) != 0u
        || !is_source(entry->name)) return 1u;
    if (scan->eligible < (uint16_t)page * PICKER_ROWS) {
        ++scan->eligible;
        return 1u;
    }
    ++scan->eligible;
    if (count < PICKER_ROWS) {
        strcpy(names[count++], entry->name);
    } else {
        more = 1u;
    }
    return 1u;
}

static uint8_t read_page(S64Dos* dos)
{
    uint8_t empty;
    PickerScan scan;
    S64DosResult result;

    count = more = cancelled = 0u;
    scan.scanned = scan.eligible = 0u;
    /* Print before the blocking directory query, including page changes. */
    clrscr(); cputs("READING LOCAL FILES...\r\nPLEASE WAIT...");
    result = s64_dos_dir_open(dos, &empty);
    if (result != S64_DOS_OK) return 0u;
    if (empty) return 1u;

    result = s64_dos_dir_read(dos, s64_uci_execute_packets,
                              on_directory_entry, &scan);
    return result == S64_DOS_OK || (cancelled && result == S64_DOS_CONSUMER_ABORTED);
}

static void show_page(void)
{
    uint8_t i;
    s64_publish_screen();
    cputs("LOCAL 8TML / 8SS / TXT FILES\r\n");
    cputs("---------------------------------------\r\n");
    for (i = 0u; i < count; ++i)
        s64_publish_file_button(3u + i * 2u, '1' + i, names[i]);
    if (!count) {
        gotoxy(1u, 5u);
        cputs("No source files on this page");
    }
    s64_publish_page_buttons(page != 0u, more);
    if (page) s64_publish_put(20u, "Previous page available", 39u);
    if (more) s64_publish_put(21u, "Next page available", 39u);
}

uint8_t s64_local_pick(S64Dos* dos, char* filename, uint8_t capacity)
{
    unsigned char key;
    page = 0u;
    if (!dos || !filename || capacity < S64_DOS_DIR_NAME_CAPACITY)
        return 3u;

    for (;;) {
        if (!read_page(dos)) return 3u;
        if (cancelled) return 0u;
        show_page();
        for (;;) {
            key = s64_publish_key();
            if (key == CH_STOP || key == '0') return 0u;
            if (key == '7') return 2u;
            if (key == '8' && page) {
                --page;
                break;
            } else if (key == '9' && more) {
                if (page >= (PICKER_SCAN_LIMIT / PICKER_ROWS)) return 3u;
                ++page;
                break;
            } else if (key >= '1' && key < (unsigned char)('1' + count)) {
                strcpy(filename, names[(uint8_t)(key - '1')]);
                return 1u;
            }
        }
    }
}
