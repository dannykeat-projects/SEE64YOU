#include <assert.h>
#include <conio.h>
#include <mouse.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "publisher/local_picker.h"
#include "publisher/standard_display.h"
#include "platform/dos_dir.h"

static const char* files[] = {
    "folder", "HIDDEN.8TML", "FILE01.8TML", "FILE02.8TML",
    "README.MD", "FILE03.8TML", "FILE04.8TML",
    "FILE05.8TML", "FILE06.8TML", "FILE07.8TML",
    "FILE08.8TML", "FILE09.8TML", "STYLE.8SS", "NOTES.TXT"
};
static unsigned char key_pos, opens;
static const char* keys;
static unsigned char unreadable;
static unsigned char working_displayed;
static unsigned char column;
static const struct mouse_info* mouse_samples;
static unsigned char mouse_sample, mouse_limit, shown;
const unsigned char mouse_def_callbacks = 0;
const unsigned char mouse_static_stddrv[] = {0};

static S64UciResult fake_open(const S64UciCommandPart* parts,
    uint8_t count, S64UciReply* reply)
{
    const char* status;
    assert(count == 1u && parts[0].length == 2u);
    assert(parts[0].data[0] == S64_DOS_TARGET_PRIMARY);
    assert(parts[0].data[1] == 0x13u);
    /* The user must see pending feedback BEFORE the synchronous DOS call. */
    assert(working_displayed);
    working_displayed = 0u;
    ++opens;
    status = unreadable ? "86,CAN'T READ DIRECTORY" : "00,OK";
    strcpy(reply->status, status);
    reply->status_length = (uint16_t)strlen(status);
    return S64_UCI_OK;
}

S64UciResult s64_uci_execute_packets(const S64UciCommandPart* parts,
    uint8_t count, S64UciReply* reply,
    S64UciPacketSink sink, void* context)
{
    uint8_t i, attribute;
    uint16_t length;
    unsigned char bytes[36];
    const char* name;
    assert(count == 1u && parts[0].length == 2u);
    assert(parts[0].data[0] == S64_DOS_TARGET_PRIMARY);
    assert(parts[0].data[1] == 0x14u);

    /* One READ_DIR command streams all entries, each in its own packet. */
    for (i = 0u; i < sizeof(files)/sizeof(files[0]); ++i) {
        name = files[i];
        attribute = i == 0u ? 0x10u : i == 1u ? 0x02u : 0x20u;
        length = (uint16_t)strlen(name);
        bytes[0] = attribute;
        memcpy(bytes + 1u, name, length + 1u);
        if (!sink(bytes, (uint16_t)(length + 2u), 1u, context))
            return S64_UCI_CONSUMER_ABORTED;
    }
    strcpy(reply->status, "00,OK");
    reply->status_length = 5u;
    return S64_UCI_OK;
}

unsigned char kbhit(void) { return keys[key_pos] == CH_STOP; }

unsigned char cgetc(void)
{
    unsigned char key = (unsigned char)keys[key_pos];
    assert(key != 0u);
    ++key_pos;
    return key;
}
void clrscr(void) { column = 0u; }
void cputs(const char* s) {
    if (strstr(s, "READING LOCAL FILES...") && strstr(s, "PLEASE WAIT..."))
        working_displayed = 1u;
    column += (unsigned char)strlen(s);
}
void cputc(char c) {(void)c; ++column;}
void gotoxy(unsigned char x,unsigned char y) {column = x; (void)y;}
unsigned char wherex(void) { return column; }
void revers(unsigned char r) {(void)r;}

unsigned char mouse_install(const unsigned char* callbacks, void* driver)
{
    assert(callbacks == &mouse_def_callbacks && driver == mouse_static_stddrv);
    return MOUSE_ERR_OK;
}

unsigned char mouse_uninstall(void) { return MOUSE_ERR_OK; }
void mouse_show(void) { ++shown; }

void mouse_info(struct mouse_info* output)
{
    assert(mouse_sample < mouse_limit);
    *output = mouse_samples[mouse_sample++];
}

static void set_mouse(const struct mouse_info* samples, unsigned char count)
{
    mouse_samples = samples;
    mouse_sample = 0u;
    mouse_limit = count;
}

static void set_keys(const char* sequence)
{
    keys = sequence;
    key_pos = 0u;
}

int main(void)
{
    /* A carried click on a new screen and a drag into a button cannot
       activate it. A fresh press can select the second row of a long name. */
    static const struct mouse_info wrapped_name[] = {
        {{32, 32}, MOUSE_BTN_LEFT},
        {{32, 32}, 0},
        {{24, 32}, MOUSE_BTN_LEFT},
        {{32, 32}, MOUSE_BTN_LEFT},
        {{32, 32}, 0},
        {{32, 32}, MOUSE_BTN_LEFT}
    };
    static const struct mouse_info paging[] = {
        {{200, 136}, 0},
        {{200, 136}, MOUSE_BTN_LEFT},
        {{0, 24}, MOUSE_BTN_LEFT},
        {{0, 24}, 0},
        {{0, 24}, MOUSE_BTN_LEFT}
    };
    S64Dos dos;
    char filename[65];
    s64_dos_init(&dos, fake_open, S64_DOS_TARGET_PRIMARY);

    set_keys("8x891");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "FILE07.8TML"));
    assert(opens == 2u);

    set_keys("94");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "STYLE.8SS"));
    set_keys("95");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "NOTES.TXT"));
    set_keys("92");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "FILE08.8TML"));
    set_keys("91");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "FILE07.8TML"));

    strcpy(filename, "UNCHANGED");
    set_keys("0");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 0u);
    assert(!strcmp(filename, "UNCHANGED"));
    set_keys("7");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 2u);
    assert(!strcmp(filename, "UNCHANGED"));
    set_keys("\003");
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 0u);
    assert(!strcmp(filename, "UNCHANGED"));
    unreadable = 1u;
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 3u);
    assert(!strcmp(filename, "UNCHANGED"));

    s64_publish_mouse_start();
    set_keys("");
    set_mouse(wrapped_name, sizeof(wrapped_name) / sizeof(wrapped_name[0]));
    s64_publish_screen();
    s64_publish_file_button(3u, '2', "long-filename-with-more-than-thirty-five-characters.8tml");
    assert(s64_publish_key() == '2');
    assert(mouse_sample == mouse_limit && shown == 1u);

    set_mouse(paging, sizeof(paging) / sizeof(paging[0]));
    unreadable = 0u;
    opens = 0u;
    assert(s64_local_pick(&dos, filename, sizeof(filename)) == 1u);
    assert(!strcmp(filename, "FILE07.8TML") && opens == 2u);
    assert(mouse_sample == mouse_limit && shown == 1u);
    s64_publish_mouse_stop();

    puts("local_picker packet-stream and mouse tests passed");
    return 0;
}
