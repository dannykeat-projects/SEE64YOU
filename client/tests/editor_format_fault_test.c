/* REU fault-injection test for the Editor formatting failure paths.
 *
 * A transient REU store fault can interrupt a formatting mutation partway.
 * These scenarios prove that the failure paths (finish_failed_format for
 * format ops, finish_content_edit + history reset for replace_selection)
 * leave a usable, recoverable document: remaining text, dirty flag, cleared
 * undo history and cleared cursor/selection state. Compiled with the REU
 * editor sources and a fault-counting document-bank store stub. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "editor.h"
#include "editor_internal.h"
#include "clipboard.h"
#include "platform/reu.h"

#define TEST_REU_BANKS 2u
#define TEST_REU_BANK_SIZE 65536u

static unsigned char fake_reu[TEST_REU_BANKS][TEST_REU_BANK_SIZE];
static unsigned int fail_document_store;
static unsigned int fail_document_read;

uint8_t s64_reu_probe(void) { return 1u; }

uint16_t s64_reu_probe_banks(void) { return TEST_REU_BANKS; }

uint8_t s64_reu_store(uint8_t bank, uint16_t address, const void* source, uint16_t length)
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

uint8_t s64_reu_load(uint8_t bank, uint16_t address, void* destination, uint16_t length)
{
    if (bank == 0u && address < S64_BUFFER_CAPACITY && fail_document_read
        && --fail_document_read == 0u) return 0u;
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

/* Remaining document text, read straight out of the simulated REU. */
static void require_text(const S64Editor* editor, const char* expected)
{
    unsigned int length = s64_buffer_length(&editor->buffer);
    unsigned int start, count;
    unsigned char readback[64];

    require(length == strlen(expected), "remaining text has the expected length");
    for (start = 0u; start < length; start += count) {
        count = s64_buffer_read(&editor->buffer, start, readback, sizeof(readback));
        require(count != 0u, "remaining text is readable");
        require(memcmp(readback, expected + start, count) == 0, "remaining text content");
    }
}

/* The failure path must mark the buffer dirty, clear the undo history and
 * clear the stale selection/mark, then rebuild the cached position. */
static void require_failed_state(S64Editor* editor, unsigned int cursor,
    unsigned int line, unsigned int column)
{
    require(editor->dirty, "failed format is dirty");
    require(!editor->selection_valid, "failed format clears the selection");
    require(!editor->mark_mode, "failed format clears the mark");
    require(s64_buffer_cursor(&editor->buffer) == cursor, "failed format cursor");
    require(editor->selection_anchor == cursor, "failed format resets the selection anchor");
    require(editor->line == line, "failed format line");
    require(editor->column == column, "failed format column");
    require(editor->history.count == 0u, "failed format clears committed history");
    require(!s64_editor_undo(editor), "failed format leaves undo unavailable");
}

int main(void)
{
    S64Editor editor;
    unsigned int replacements;
    unsigned int i;
    char source[182] = ".";
    char expanded[242] = ".";
    char first_batch[242];

    memset(fake_reu, 0, sizeof(fake_reu));

    /* Scenario 1: heading replacement fails after deleting the old prefix.
     * "## Heading" (no trailing newline) keeps the cursor inside the heading
     * line, so format_heading(1) deletes the "## " prefix and inserts "# ".
     * A store fault on the first inserted byte interrupts the replacement
     * after the delete, leaving the heading body without any prefix. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"## Headin", 9u), "heading fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_insert(&editor, 'g'), "complete heading with an undoable edit");
    require(editor.history.cursor != 0u, "heading fixture has an undo entry");
    s64_editor_mark_saved(&editor);
    s64_editor_toggle_mark(&editor);
    s64_editor_home(&editor);
    require(editor.mark_mode && s64_editor_has_selection(&editor)
        && editor.selection_anchor == 10u && s64_buffer_cursor(&editor.buffer) == 0u,
        "heading fixture has a reverse marked selection anchored at EOF");
    fail_document_store = 2u; /* the delete's gap-transfer store lands, then the
                               * first "# " insert store faults (the history
                               * capture at base 61440 is not a document-bank
                               * store, so it stays outside the count) */
    require(!s64_editor_format_heading(&editor, 1u),
        "heading replacement fails after deleting the old prefix");
    require_text(&editor, "Heading"); /* 7 bytes: the delete proved the body */
    require_failed_state(&editor, 0u, 1u, 1u); /* the interrupted insert leaves
                                                * the cursor at the line start */

    /* The failure path must leave a usable document: a clean retry of the same
     * heading re-adds the "# " prefix. The fixture has no trailing newline. */
    fail_document_store = 0u;
    require(s64_editor_format_heading(&editor, 1u), "heading retry succeeds");
    require_text(&editor, "# Heading");
    require(editor.dirty, "retry keeps the document dirty");

    /* Scenario 2: Find/Replace fails after inserting part of the replacement.
     * find_next("abc") selects the whole document, then replace_selection("xyz")
     * deletes it and inserts the replacement one byte at a time. A store fault
     * on the second inserted byte interrupts the replacement after "x", leaving
     * a partial replacement and a usable cursor. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab", 2u), "find fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_insert(&editor, 'c'), "complete match with an undoable edit");
    require(editor.history.cursor != 0u, "replace fixture has an undo entry");
    s64_editor_mark_saved(&editor);
    require(s64_editor_find_next(&editor, "abc", 1u), "find selects the match");
    require(s64_editor_has_selection(&editor), "find created a selection");
    fail_document_store = 3u; /* the delete's gap-transfer store lands, "x"
                               * inserts, then the second "y" insert store
                               * faults, leaving "x" only (the history capture
                               * at base 61440 stays outside the count) */
    require(!s64_editor_replace_selection(&editor, "xyz"),
        "Find/Replace fails after inserting part of the replacement");
    require_text(&editor, "x"); /* the delete proved "abc", "x" inserted, "y" failed */
    require_failed_state(&editor, 1u, 1u, 2u); /* cursor sits after the partial
                                                * replacement, history discarded */

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab ab", 5u), "Replace All fixture");
    s64_editor_document_loaded(&editor);
    fail_document_read = 1u;
    replacements = 99u;
    require(s64_editor_replace_all(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 0u && !editor.dirty && s64_buffer_read_error(&editor.buffer),
        "Replace All reports a failed preflight before modifying the document");
    require_text(&editor, "ab ab");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab a", 4u), "partial Replace All fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_insert(&editor, 'b') && editor.history.cursor != 0u,
        "partial Replace All fixture has an undo entry");
    s64_editor_mark_saved(&editor);
    fail_document_store = 4u;
    require(s64_editor_replace_all(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 1u, "Replace All reports a failed second replacement and one completed change");
    require_text(&editor, "xyz ");
    require_failed_state(&editor, 4u, 1u, 5u);

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"a target a", 10u),
        "wrapping search fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 2u), "forward search start");
    s64_editor_document_loaded(&editor);
    fail_document_read = 1u;
    require(!s64_editor_find_next(&editor, "target", 1u)
        && s64_buffer_read_error(&editor.buffer) && !s64_editor_has_selection(&editor)
        && s64_buffer_cursor(&editor.buffer) == 2u, "failed read must not trigger a forward wrap");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"a target a", 10u),
        "reverse wrapping search fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 7u), "reverse search start");
    s64_editor_document_loaded(&editor);
    fail_document_read = 1u;
    require(!s64_editor_find_previous(&editor, "target", 1u)
        && s64_buffer_read_error(&editor.buffer) && !s64_editor_has_selection(&editor)
        && s64_buffer_cursor(&editor.buffer) == 7u, "failed read must not trigger a reverse wrap");

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"alpha beta", 10u),
        "word navigation fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 0u), "word navigation start");
    s64_editor_document_loaded(&editor);
    s64_editor_toggle_mark(&editor);
    fail_document_read = 2u; /* The word read succeeds and the separator read fails. */
    s64_editor_word_right(&editor);
    require(s64_buffer_read_error(&editor.buffer) && editor.mark_mode
        && editor.selection_anchor == 0u && !s64_editor_has_selection(&editor)
        && s64_buffer_cursor(&editor.buffer) == 0u && editor.column == 1u,
        "failed separator read leaves Word Right cursor and mark in place");

    for (i = 0; i < 60u; ++i) {
        memcpy(source + 1u + i * 3u, "ab ", 3u);
        memcpy(expanded + 1u + i * 4u, "xyz ", 4u);
    }
    source[180] = expanded[240] = '\0'; /* End on the last match. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)source, sizeof(source) - 2u),
        "dense replacement fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_replace_all_batched(&editor, "ab", "ab", &replacements) == S64_REPLACE_UNCHANGED
        && replacements == 0u && !editor.dirty, "identical Replace All leaves the document clean");
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements) == S64_REPLACE_OK
        && replacements == 60u, "dense expansion includes matches crossing read boundaries");
    require_text(&editor, expanded);
    require(s64_editor_undo(&editor), "dense expansion is one undoable edit");
    require_text(&editor, source);

    memcpy(first_batch, expanded, 64u);
    strcpy(first_batch + 64u, source + 48u);
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)source, sizeof(source) - 2u),
        "second staged replacement write-fault fixture");
    s64_editor_document_loaded(&editor);
    fail_document_store = 5u; /* Three gap moves, one committed batch, then a failed write. */
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 16u, "failed second batch reports only the committed replacements");
    require_text(&editor, first_batch);

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)source, sizeof(source) - 2u),
        "dense replacement write-fault fixture");
    s64_editor_document_loaded(&editor);
    fail_document_store = 4u; /* Three gap moves followed by the first staged batch. */
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 0u, "failed staged write reports zero completed replacements");
    require_text(&editor, source);

    puts("REU editor format fault-injection tests passed");
    return 0;
}
