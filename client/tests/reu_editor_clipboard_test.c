#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clipboard.h"
#include "editor.h"
#include "platform/reu.h"

#define TEST_REU_BANKS 2u
#define TEST_REU_BANK_SIZE 65536u
#define TEST_TEXT_LENGTH 1024u
/* The fault occurs after the first clipboard block has been staged. */
#ifdef S64_INDEPENDENT_EDITOR
#define FIRST_PASTE_BLOCK (sizeof(s64_editor_scan))
#else
#define FIRST_PASTE_BLOCK 159u
#endif

static unsigned char fake_reu[TEST_REU_BANKS][TEST_REU_BANK_SIZE];
static unsigned int fail_clipboard_read;
static unsigned int fail_document_store;
static unsigned int fail_document_read;

uint8_t s64_reu_probe(void)
{
    return 1u;
}

uint16_t s64_reu_probe_banks(void)
{
    return TEST_REU_BANKS;
}

uint8_t s64_reu_store(
    uint8_t bank,
    uint16_t address,
    const void* source,
    uint16_t length
)
{
    if (bank == 0u && address < S64_BUFFER_CAPACITY && fail_document_store
        && --fail_document_store == 0u) {
        return 0u;
    }
    if (bank >= TEST_REU_BANKS || source == 0
        || (unsigned long)address + length > TEST_REU_BANK_SIZE) {
        return 0u;
    }

    memcpy(&fake_reu[bank][address], source, length);
    return 1u;
}

uint8_t s64_reu_load(
    uint8_t bank,
    uint16_t address,
    void* destination,
    uint16_t length
)
{
    if (bank == 0u && address < S64_BUFFER_CAPACITY && fail_document_read
        && --fail_document_read == 0u) return 0u;
    if (bank == 1u && address < S64_CLIPBOARD_CAPACITY && fail_clipboard_read
        && --fail_clipboard_read == 0u) {
        return 0u;
    }
    if (bank >= TEST_REU_BANKS || destination == 0
        || (unsigned long)address + length > TEST_REU_BANK_SIZE) {
        return 0u;
    }

    memcpy(destination, &fake_reu[bank][address], length);
    return 1u;
}

static void require(int condition, const char* message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static unsigned char fixture_value(unsigned int index)
{
    return (unsigned char)('A' + (index % 26u));
}

static void require_document(const S64Editor* editor, unsigned int length)
{
    unsigned int i;

    require(s64_buffer_length(&editor->buffer) == length, "document length");
    for (i = 0u; i < length; ++i) {
        require(
            s64_buffer_char_at(&editor->buffer, i) == fixture_value(i),
            "document content"
        );
    }
}

static void require_replacement(const S64Editor* editor, unsigned int length)
{
    unsigned char flank[4];
    unsigned int i;

    require(s64_buffer_length(&editor->buffer) == length + 8u, "replacement document length");
    require(s64_buffer_read(&editor->buffer, 0u, flank, sizeof(flank)) == sizeof(flank)
        && !memcmp(flank, "pre\n", sizeof(flank)), "replacement retains prefix");
    for (i = 0u; i < length; ++i) {
        require(s64_buffer_char_at(&editor->buffer, 4u + i) == fixture_value(i),
            "replacement preserves clipboard bytes in order");
    }
    require(s64_buffer_read(&editor->buffer, 4u + length, flank, sizeof(flank)) == sizeof(flank)
        && !memcmp(flank, "\nend", sizeof(flank)), "replacement retains suffix");
}

int main(void)
{
    S64Editor editor;
    S64Clipboard clipboard;
    unsigned char readback[64];
    unsigned int i;

    memset(fake_reu, 0, sizeof(fake_reu));
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);

    for (i = 0u; i < TEST_TEXT_LENGTH; ++i) {
        require(
            s64_editor_insert(&editor, fixture_value(i)),
            "insert REU editor fixture"
        );
    }

    s64_editor_select_all(&editor);
    require(s64_editor_copy(&editor, &clipboard), "copy >256 bytes to REU clipboard");
    require(clipboard.length == TEST_TEXT_LENGTH, "large clipboard length");
    require(
        s64_clipboard_read(&clipboard, 500u, readback, sizeof(readback)) == sizeof(readback),
        "read middle of REU clipboard"
    );
    for (i = 0u; i < sizeof(readback); ++i) {
        require(
            readback[i] == fixture_value(500u + i),
            "REU clipboard content"
        );
    }

    s64_editor_init(&editor);
    require(s64_editor_paste(&editor, &clipboard), "paste >256 bytes from REU clipboard");
    require_document(&editor, TEST_TEXT_LENGTH);

    s64_editor_select_all(&editor);
    require(s64_editor_cut(&editor, &clipboard), "cut >256 bytes to REU clipboard");
    require(s64_buffer_length(&editor.buffer) == 0u, "large cut clears document");
    require(clipboard.length == TEST_TEXT_LENGTH, "large cut preserves clipboard");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"aZ", 2u),
        "midpoint paste fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 1u), "jump away from EOF gap");
    s64_editor_document_loaded(&editor);
    fail_clipboard_read = 1u;
    require(!s64_editor_paste(&editor, &clipboard) && !editor.dirty
        && s64_buffer_length(&editor.buffer) == 2u
        && s64_buffer_char_at(&editor.buffer, 0u) == 'a'
        && s64_buffer_char_at(&editor.buffer, 1u) == 'Z',
        "failed first clipboard read leaves midpoint text intact");
    require(s64_editor_paste(&editor, &clipboard)
        && s64_buffer_length(&editor.buffer) == TEST_TEXT_LENGTH + 2u
        && s64_buffer_char_at(&editor.buffer, 0u) == 'a'
        && s64_buffer_char_at(&editor.buffer, 1u) == fake_reu[1][0]
        && s64_buffer_char_at(&editor.buffer, TEST_TEXT_LENGTH) == fake_reu[1][TEST_TEXT_LENGTH - 1u]
        && s64_buffer_char_at(&editor.buffer, TEST_TEXT_LENGTH + 1u) == 'Z',
        "midpoint paste preserves the staged clipboard and both sides of the gap");

    /* One-shot failures leave recoverable partial text, never a clean document. */
    s64_editor_init(&editor);
    fail_clipboard_read = 1u;
    require(!s64_editor_paste(&editor, &clipboard), "first clipboard read fails");
    require(!editor.dirty, "no-op failed paste stays clean");
    require(s64_buffer_length(&editor.buffer) == 0u, "first read leaves bytes intact");

    fail_clipboard_read = 2u;
    require(!s64_editor_paste(&editor, &clipboard), "second clipboard read fails");
    require(editor.dirty, "partial clipboard paste is dirty");
    require_document(&editor, FIRST_PASTE_BLOCK);
    require(editor.column == FIRST_PASTE_BLOCK + 1u, "partial paste cursor is recalculated");
    require(!s64_editor_undo(&editor), "partial paste discards unreliable history");

    s64_editor_init(&editor);
    fail_document_store = 2u;
    require(!s64_editor_paste(&editor, &clipboard), "midpaste document write fails");
    require(editor.dirty, "partial failed write is dirty");
    require_document(&editor, FIRST_PASTE_BLOCK);
    require(editor.column == FIRST_PASTE_BLOCK + 1u, "failed write cursor is recalculated");
    require(!s64_editor_undo(&editor), "failed write discards unreliable history");

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'x'), "selection failure fixture");
    s64_editor_mark_saved(&editor);
    s64_editor_select_all(&editor);
    fail_clipboard_read = 1u;
    require(!s64_editor_paste(&editor, &clipboard), "replacement clipboard read fails");
    require(editor.dirty, "deleted selection is dirty after failed paste");
    require(s64_buffer_length(&editor.buffer) == 0u, "failed replacement preserves current bytes");
    require(!s64_editor_undo(&editor), "failed replacement discards unreliable history");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"pre\ncut\nend", 11u),
        "partial replacement fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_go_to_line(&editor, 2u), "position on replacement row");
    s64_editor_toggle_mark(&editor);
    s64_editor_end(&editor);
    require(s64_editor_has_selection(&editor), "select only the middle line");
    fail_clipboard_read = 2u;
    require(!s64_editor_paste(&editor, &clipboard), "replacement fails after the first block");
    require_replacement(&editor, FIRST_PASTE_BLOCK);
    require(editor.dirty && editor.line == 2u && editor.column == FIRST_PASTE_BLOCK + 1u
        && !editor.mark_mode && !s64_editor_has_selection(&editor), "partial replacement leaves a usable cursor");
    require(!s64_editor_undo(&editor) && clipboard.length == TEST_TEXT_LENGTH,
        "partial replacement invalidates old history and keeps clipboard");
    s64_editor_toggle_mark(&editor);
    s64_editor_home(&editor);
    /* Wrapped Home may stop at the visual row start. Extend back to the
     * first inserted byte before retrying the failed replacement. */
    while (s64_buffer_cursor(&editor.buffer) > 4u) s64_editor_left(&editor);
    require(s64_editor_has_selection(&editor) && s64_editor_paste(&editor, &clipboard),
        "reselect the partial replacement and retry");
    require_replacement(&editor, TEST_TEXT_LENGTH);
    require(!s64_editor_undo(&editor), "oversized replacement does not revive older history");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"one two", 7u),
        "word deletion read-fault fixture");
    fail_document_read = 1u;
    require(!s64_editor_delete_previous_word(&editor), "failed word scan refuses deletion");
    require(s64_buffer_read_error(&editor.buffer)
        && s64_buffer_length(&editor.buffer) == 7u
        && !memcmp(fake_reu[0], "one two", 7u), "word scan failure preserves source");
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"one two", 7u), "cut fixture");
    s64_editor_select_all(&editor);
    fail_document_read = 1u;
    require(!s64_editor_cut(&editor, &clipboard), "failed copy refuses cut");
    require(clipboard.length == 0u && s64_buffer_length(&editor.buffer) == 7u,
        "failed cut retains source and exposes no partial clipboard");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"abc", 3u),
        "overwrite failure fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 1u), "position overwrite cursor");
    s64_editor_document_loaded(&editor);
    s64_editor_toggle_insert(&editor);
    fail_document_store = 1u;
    require(!s64_editor_insert(&editor, 'z'), "overwrite reports a failed document write");
    require(!editor.dirty && s64_buffer_cursor(&editor.buffer) == 1u,
        "failed overwrite preserves cursor and saved state");
    require(s64_buffer_read(&editor.buffer, 0u, readback, sizeof(readback)) == 3u
        && !memcmp(readback, "abc", 3u), "failed overwrite preserves source bytes");
    require(s64_editor_insert(&editor, 'z'), "overwrite can be retried");
    require(s64_buffer_read(&editor.buffer, 0u, readback, sizeof(readback)) == 3u
        && !memcmp(readback, "azc", 3u), "successful overwrite replaces exactly one byte");
    require(s64_editor_undo(&editor) && !editor.dirty, "overwrite undo restores saved state");

    s64_editor_select_all(&editor);
    fail_document_store = 1u;
    require(!s64_editor_insert(&editor, 'z'), "selection replacement reports a failed write");
    require(!editor.dirty && s64_editor_has_selection(&editor),
        "failed selection replacement preserves selection and saved state");
    require(s64_buffer_read(&editor.buffer, 0u, readback, sizeof(readback)) == 3u
        && !memcmp(readback, "abc", 3u), "failed selection replacement preserves source bytes");
    require(s64_editor_insert(&editor, 'z'), "selection replacement can be retried");
    require(s64_buffer_read(&editor.buffer, 0u, readback, sizeof(readback)) == 1u
        && readback[0] == 'z', "successful selection replacement leaves the new byte");
    require(s64_editor_undo(&editor) && s64_editor_has_selection(&editor),
        "undo selection replacement restores the selection");
    require(s64_buffer_read(&editor.buffer, 0u, readback, sizeof(readback)) == 3u
        && !memcmp(readback, "abc", 3u), "undo selection replacement restores source bytes");
    puts("REU editor clipboard tests passed");
    return 0;
}
