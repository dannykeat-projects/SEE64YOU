#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "editor.h"
#include "platform/reu.h"

#define TEST_REU_BANKS 2u
#define TEST_REU_BANK_SIZE 65536u

static unsigned char fake_reu[TEST_REU_BANKS][TEST_REU_BANK_SIZE];
static unsigned char saw_history_metadata_store;
static unsigned char wrote_clipboard_region;
static unsigned char fail_payload_store;
static unsigned char fail_document_store;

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
    if (fail_payload_store && bank == 0u && address >= S64_BUFFER_CAPACITY
        && --fail_payload_store == 0u) {
        return 0u;
    }
    if (fail_document_store && bank == 0u && address < S64_BUFFER_CAPACITY
        && --fail_document_store == 0u) return 0u;
    if (bank == 1u) {
        if (address >= S64_CLIPBOARD_CAPACITY) {
            saw_history_metadata_store = 1u;
        } else {
            wrote_clipboard_region = 1u;
        }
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

static void require_text(
    const S64Editor* editor,
    const char* expected,
    const char* message
)
{
    unsigned int i;
    unsigned int length = (unsigned int)strlen(expected);

    require(s64_buffer_length(&editor->buffer) == length, message);
    for (i = 0u; i < length; ++i) {
        require(
            s64_buffer_char_at(&editor->buffer, i) == (unsigned char)expected[i],
            message
        );
    }
}

static void break_typing_transaction(S64Editor* editor)
{
    s64_editor_left(editor);
    s64_editor_right(editor);
}

int main(void)
{
    S64Editor editor;
    S64Clipboard clipboard;
    char swap_fixture[193];
    unsigned int i;

    memset(fake_reu, 0, sizeof(fake_reu));
    require(
        sizeof(S64History) <= 8u,
        "REU history bookkeeping stays compact in conventional RAM"
    );
    fake_reu[1][0] = 0x5au;
    fake_reu[1][S64_CLIPBOARD_CAPACITY - 1u] = 0xa5u;

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'a'), "insert a");
    require(s64_editor_insert(&editor, 'b'), "insert b");
    require(s64_editor_insert(&editor, 'c'), "insert c");
    s64_editor_left(&editor);
    require(s64_editor_insert(&editor, 'X'), "insert second transaction");
    s64_editor_end(&editor);
    require(s64_editor_insert(&editor, '!'), "insert third transaction");
    require_text(&editor, "abXc!", "three transaction fixture");

    require(s64_editor_undo(&editor), "undo third transaction");
    require_text(&editor, "abXc", "first undo");
    require(s64_editor_undo(&editor), "undo second transaction");
    require_text(&editor, "abc", "second undo");
    require(s64_editor_undo(&editor), "undo first transaction");
    require_text(&editor, "", "third undo");
    require(!s64_editor_undo(&editor), "no fourth undo");

    require(s64_editor_redo(&editor), "redo first transaction");
    require_text(&editor, "abc", "first redo");
    require(s64_editor_redo(&editor), "redo second transaction");
    require_text(&editor, "abXc", "second redo");
    require(s64_editor_redo(&editor), "redo third transaction");
    require_text(&editor, "abXc!", "third redo");
    require(!s64_editor_redo(&editor), "no fourth redo");

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'a'), "saved-state insert");
    s64_editor_mark_saved(&editor);
    require(!editor.dirty, "mark saved is clean");
    require(s64_editor_insert(&editor, 'b'), "edit after save");
    require(editor.dirty, "edit after save is dirty");
    require(s64_editor_undo(&editor), "undo to saved state");
    require_text(&editor, "a", "saved state content");
    require(!editor.dirty, "undo to saved state is clean");
    require(s64_editor_undo(&editor), "undo before saved state");
    require_text(&editor, "", "pre-save content");
    require(editor.dirty, "undo before saved state is dirty");
    require(s64_editor_redo(&editor), "redo to saved state");
    require_text(&editor, "a", "redo saved content");
    require(!editor.dirty, "redo to saved state is clean");
    require(s64_editor_redo(&editor), "redo after saved state");
    require_text(&editor, "ab", "redo edited content");
    require(editor.dirty, "redo after saved state is dirty");

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'a'), "branch insert a");
    break_typing_transaction(&editor);
    require(s64_editor_insert(&editor, 'b'), "branch insert b");
    require(s64_editor_undo(&editor), "branch undo b");
    require_text(&editor, "a", "branch undo content");
    require(s64_editor_insert(&editor, 'c'), "branch replacement edit");
    require_text(&editor, "ac", "branch replacement content");
    require(!s64_editor_redo(&editor), "new edit discards redo branch");

    s64_editor_init(&editor);
    for (i = 0u; i < 20u; ++i) {
        require(
            s64_editor_insert(&editor, (unsigned char)('a' + i)),
            "ring insert"
        );
        break_typing_transaction(&editor);
    }
    require(s64_buffer_length(&editor.buffer) == 20u, "ring fixture length");

    for (i = 0u; i < S64_HISTORY_LEVELS; ++i) {
        require(s64_editor_undo(&editor), "ring undo retained transaction");
    }
    require(
        s64_buffer_length(&editor.buffer) == 4u,
        "ring retains newest sixteen undo levels"
    );
    require(!s64_editor_undo(&editor), "ring drops oldest transactions");

    for (i = 0u; i < S64_HISTORY_LEVELS; ++i) {
        require(s64_editor_redo(&editor), "ring redo retained transaction");
    }
    require(s64_buffer_length(&editor.buffer) == 20u, "ring redo restores document");
    require(!s64_editor_redo(&editor), "ring redo exhausted");

    require(saw_history_metadata_store, "history metadata is stored in REU bank 1");
    require(!wrote_clipboard_region, "history metadata stays above clipboard region");
    require(fake_reu[1][0] == 0x5au, "history preserves clipboard start");
    require(
        fake_reu[1][S64_CLIPBOARD_CAPACITY - 1u] == 0xa5u,
        "history preserves clipboard end"
    );

    /* A swap can alter bytes before its payload store fails. */
    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'a'), "failed undo fixture");
    s64_editor_select_all(&editor);
    require(s64_editor_insert(&editor, 'b'), "failed undo replacement");
    s64_editor_mark_saved(&editor);
    fail_payload_store = 1u;
    require(!s64_editor_undo(&editor), "undo reports failed swap");
    require_text(&editor, "a", "failed undo retains current bytes");
    require(editor.dirty, "failed undo marks document dirty");
    require(editor.history.count == 0u, "failed undo invalidates history");
    require(!s64_editor_undo(&editor) && !s64_editor_redo(&editor), "failed undo cannot retry stale history");

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, 'a'), "failed redo fixture");
    s64_editor_select_all(&editor);
    require(s64_editor_insert(&editor, 'b'), "failed redo replacement");
    require(s64_editor_undo(&editor), "prepare redo swap");
    s64_editor_mark_saved(&editor);
    fail_payload_store = 1u;
    require(!s64_editor_redo(&editor), "redo reports failed swap");
    require_text(&editor, "b", "failed redo retains current bytes");
    require(editor.dirty, "failed redo marks document dirty");
    require(editor.history.count == 0u, "failed redo invalidates history");
    require(!s64_editor_undo(&editor) && !s64_editor_redo(&editor), "failed redo cannot retry stale history");

    s64_editor_init(&editor);
    require(s64_editor_insert(&editor, '\n'), "failed swap position fixture");
    s64_editor_select_all(&editor);
    require(s64_editor_insert(&editor, 'b'), "failed swap position replacement");
    fail_payload_store = 1u;
    require(!s64_editor_undo(&editor), "failed swap changes line structure");
    require(editor.line == 2u && editor.column == 1u, "failed swap invalidates cached position");
    require(!editor.selection_valid && !editor.mark_mode, "failed swap clears stale selection");

    s64_editor_init(&editor);
    memset(swap_fixture, 'a', sizeof(swap_fixture) - 1u);
    swap_fixture[sizeof(swap_fixture) - 1u] = '\0';
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)swap_fixture,
        sizeof(swap_fixture) - 1u), "multi-block undo fixture");
    s64_editor_document_loaded(&editor);
    s64_clipboard_init(&clipboard);
    memset(swap_fixture, 'b', sizeof(swap_fixture) - 1u);
    clipboard.length = sizeof(swap_fixture) - 1u;
    require(s64_clipboard_write(&clipboard, 0u, (const unsigned char*)swap_fixture,
        clipboard.length), "seed multi-block replacement");
    s64_editor_select_all(&editor);
    require(s64_editor_paste(&editor, &clipboard), "multi-block undo replacement");
    s64_editor_mark_saved(&editor);
    fail_payload_store = 2u;
    require(!s64_editor_undo(&editor), "undo fails writing the second history block");
    memset(swap_fixture, 'a', 128u);
    require_text(&editor, swap_fixture, "partial undo preserves untouched suffix");
    require(editor.dirty && !s64_editor_undo(&editor) && !s64_editor_redo(&editor),
        "partial undo keeps unsaved text and drops stale history");
    s64_editor_select_all(&editor);
    require(s64_editor_insert(&editor, 'x') && s64_editor_undo(&editor),
        "editing and a fresh undo work after a partial undo failure");
    require_text(&editor, swap_fixture, "fresh undo restores the exact recovery text");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"abcdef", 6u),
        "split-gap undo fixture");
    s64_editor_document_loaded(&editor);
    s64_editor_select_all(&editor);
    require(s64_editor_replace_selection(&editor, "UVWXYZ"), "prepare split-gap undo");
    require(s64_buffer_delete_range(&editor.buffer, 3u, 4u)
        && s64_buffer_insert(&editor.buffer, 'X')
        && s64_buffer_move_cursor(&editor.buffer, 6u), "move the gap without changing source");
    require(s64_editor_undo(&editor), "undo overwrites across the gap");
    require_text(&editor, "abcdef", "split-gap undo restores both sides");
    s64_editor_mark_saved(&editor);
    fail_document_store = 2u;
    require(!s64_editor_redo(&editor), "report a failed overwrite after crossing the gap");
    require_text(&editor, "UVWXef", "failed overwrite retains length and untouched suffix");
    require(s64_buffer_cursor(&editor.buffer) == 4u && editor.dirty
        && !s64_editor_undo(&editor) && !s64_editor_redo(&editor),
        "partial overwrite leaves a valid cursor and clears unreliable history");

    s64_editor_init(&editor);
    require(!s64_editor_undo(&editor) && !s64_editor_redo(&editor), "empty history is unavailable");
    require(!editor.dirty, "empty history remains clean");

    puts("REU multi-level history tests passed");
    return 0;
}
