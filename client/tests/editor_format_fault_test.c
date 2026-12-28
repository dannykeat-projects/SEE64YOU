/* REU fault-injection test for the Editor formatting failure paths.
 *
 * A transient REU store fault can interrupt a formatting mutation partway.
 * These scenarios prove that the failure paths leave a usable, recoverable
 * document: a staged single Replace restores its original bytes, dirty
 * flag, selection and cursor and discards the captured history, while
 * format ops and the delete-first replace path rebuild position state with
 * cleared undo history and cleared cursor/selection state. Compiled with
 * the REU editor sources and a fault-counting document-bank store stub. */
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

/* Full-capacity document fixture shared by the near-capacity Replace and
 * the zero-width gap delete regressions. */
static char capacity_source[S64_BUFFER_CAPACITY];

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

/* A staged single Replace that fails before consuming its selection must
 * leave the fixture exactly intact: original bytes, clean flag, live
 * selection, restored cursor and cached position, with the captured
 * history discarded and undo unavailable. */
static void require_untouched_replace_failure(S64Editor* editor)
{
    require_text(editor, "abc");
    require(!editor->dirty, "failed replace preserves the clean flag");
    require(editor->selection_valid && editor->selection_anchor == 0u
        && !editor->mark_mode, "failed replace preserves the selection");
    require(s64_buffer_cursor(&editor->buffer) == 3u,
        "failed replace restores the cursor");
    require(editor->line == 1u && editor->column == 4u
        && editor->position_cursor == 3u,
        "failed replace preserves the cached position");
    require(editor->history.count == 0u,
        "failed replace discards committed history");
    require(!s64_editor_undo(editor), "failed replace leaves undo unavailable");
}

/* Near-capacity regression: a 61,439-byte document leaves one free byte,
 * so replacing the trailing "ab" with "xyz" grows it to exactly the
 * 61,440-byte capacity. The staged write fault (gap move lands, then the
 * staged store faults) must leave the whole document, the selection and
 * the clean flag intact for the single Replace entry point, while the
 * batched entry point interrupts with zero replacements. A clean retry
 * completes the suffix replacement at capacity in both modes. */
static void require_near_capacity_replace(void)
{
    static char expected[S64_BUFFER_CAPACITY + 1u];
    S64Editor editor;
    unsigned int replacements;
    const unsigned int n = sizeof(capacity_source) - 1u;

    memset(capacity_source, 'z', n);
    capacity_source[n - 2u] = 'a';
    capacity_source[n - 1u] = 'b';
    capacity_source[n] = '\0';
    memcpy(expected, capacity_source, n + 1u);
    expected[n - 2u] = 'x';
    expected[n - 1u] = 'y';
    expected[n] = 'z';
    expected[n + 1u] = '\0';

    /* Single Replace: find_next selects the trailing match; the staged
     * write fault must preserve the document, the selection and the clean
     * flag, and the retry must complete at capacity. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)capacity_source, n),
        "near-capacity single Replace fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_find_next(&editor, "ab", 1u),
        "near-capacity find selects the trailing match");
    require(s64_editor_has_selection(&editor),
        "near-capacity find created a selection");
    fail_document_store = 2u; /* the gap move lands, then the staged write faults */
    require(!s64_editor_replace_selection(&editor, "xyz"),
        "near-capacity Replace fails on the staged write");
    require_text(&editor, capacity_source);
    require(!editor.dirty, "near-capacity failed Replace preserves the clean flag");
    require(editor.selection_valid && editor.selection_anchor == n - 2u
        && s64_buffer_cursor(&editor.buffer) == n,
        "near-capacity failed Replace preserves the selection");
    fail_document_store = 0u;
    require(s64_editor_replace_selection(&editor, "xyz"),
        "near-capacity Replace retry succeeds");
    require_text(&editor, expected);

    /* Batched Replace All: no selection; the same fault must interrupt with
     * zero replacements and an intact document. The retry completes at capacity. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)capacity_source, n),
        "near-capacity batched Replace fixture");
    s64_editor_document_loaded(&editor);
    require(!s64_editor_has_selection(&editor), "batched fixture has no selection");
    fail_document_store = 2u;
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements)
        == S64_REPLACE_INTERRUPTED && replacements == 0u,
        "near-capacity batched Replace interrupts with zero replacements");
    require_text(&editor, capacity_source);
    fail_document_store = 0u;
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements)
        == S64_REPLACE_OK && replacements == 1u,
        "near-capacity batched Replace retry succeeds");
    require_text(&editor, expected);
}

/* Moving a zero-width gap must not access the document bank. */
static void require_full_buffer_range_delete(void)
{
    S64Editor editor;
    unsigned int i;

    for (i = 0u; i < S64_BUFFER_CAPACITY; ++i) {
        capacity_source[i] = (char)('a' + (i % 26u));
    }

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)capacity_source, S64_BUFFER_CAPACITY),
        "full-capacity range-delete fixture");
    s64_editor_document_loaded(&editor);
    require(s64_buffer_length(&editor.buffer) == S64_BUFFER_CAPACITY,
        "full-capacity fixture leaves no free bytes");

    fail_document_read = fail_document_store = 1u;
    require(s64_buffer_delete_range(&editor.buffer, 1u, 2u),
        "zero-width gap range delete succeeds without a store");
    require(fail_document_read == 1u && fail_document_store == 1u,
        "zero-width gap range delete attempts no document-bank transfer");
    fail_document_read = fail_document_store = 0u;
    memmove(capacity_source + 1u, capacity_source + 2u, S64_BUFFER_CAPACITY - 2u);
    capacity_source[S64_BUFFER_CAPACITY - 1u] = '\0';
    require_text(&editor, capacity_source);
    require(s64_buffer_length(&editor.buffer) == S64_BUFFER_CAPACITY - 1u
        && s64_buffer_cursor(&editor.buffer) == 1u,
        "zero-width gap range delete keeps the bytes, cursor and length");
}

int main(void)
{
    S64Editor editor;
    S64Clipboard clipboard;
    unsigned int replacements;
    unsigned int i;
    char source[182] = ".";
    char expanded[242] = ".";
    char first_batch[242];

    memset(fake_reu, 0, sizeof(fake_reu));

    /* 32-byte query boundary: the unique 32-'q' match at offset 223 is the
     * last possible candidate start (255 - 32) and the last candidate of
     * the first 255-byte scan read in the independent editor; it is also
     * the first candidate of the reverse scan. Both directions must
     * select [223,255). */
    {
        char query[33];

        memset(query, 'q', 32u);
        query[32] = '\0';
        memset(capacity_source, 'x', 255u);
        memset(capacity_source + 223u, 'q', 32u);

        s64_editor_init(&editor);
        require(s64_buffer_append(&editor.buffer,
            (const unsigned char*)capacity_source, 255u),
            "255-byte scan-boundary fixture");
        require(s64_buffer_move_cursor(&editor.buffer, 0u),
            "scan-boundary forward start");
        s64_editor_document_loaded(&editor);
        require(s64_editor_find_next(&editor, query, 0u),
            "32-byte query finds the boundary match");
        require(editor.selection_valid && editor.selection_anchor == 223u
            && s64_buffer_cursor(&editor.buffer) == 255u,
            "forward scan selects [223,255)");

        s64_editor_clear_selection(&editor);
        require(s64_buffer_move_cursor(&editor.buffer, 255u),
            "scan-boundary reverse start");
        s64_editor_document_loaded(&editor);
        require(s64_editor_find_previous(&editor, query, 0u),
            "32-byte query finds the first reverse candidate");
        require(editor.selection_valid && editor.selection_anchor == 223u
            && s64_buffer_cursor(&editor.buffer) == 255u,
            "reverse scan selects [223,255)");
    }

    /* Failed Cut regression: the clipboard copy lands in REU bank 1, so it
     * succeeds even though the delete's gap move faults on the document bank.
     * The failed cut must keep the copied clipboard, the marked selection,
     * the clean flag and the text, while discarding the captured history. */
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab", 2u), "cut fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_insert(&editor, 'c'),
        "complete the cut text with an undoable edit");
    require(editor.history.cursor != 0u, "cut fixture has an undo entry");
    s64_editor_mark_saved(&editor);
    s64_editor_toggle_mark(&editor);
    s64_editor_home(&editor);
    require(editor.mark_mode && s64_editor_has_selection(&editor)
        && editor.selection_anchor == 3u && s64_buffer_cursor(&editor.buffer) == 0u,
        "cut fixture has a reverse marked selection anchored at EOF");
    fail_document_store = 1u;
    require(!s64_editor_cut(&editor, &clipboard),
        "cut fails on the delete gap move");
    require(fail_document_store == 0u, "failed cut consumed the injected fault");
    require(clipboard.length == 3u && memcmp(fake_reu[1], "abc", 3u) == 0,
        "failed cut leaves the copied clipboard");
    require(editor.history.count == 0u, "failed cut discards the captured history");
    require(editor.selection_valid && editor.selection_anchor == 3u
        && editor.mark_mode && s64_buffer_cursor(&editor.buffer) == 0u,
        "failed cut preserves the marked selection");
    require(!editor.dirty, "failed cut preserves the clean flag");
    require_text(&editor, "abc");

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

    /* Scenario 2: Find/Replace stages its replacement in the free gap
     * before consuming the selection. A store fault on the gap transfer
     * or the staged write leaves the original bytes, clean flag, live
     * selection and cursor intact, with the captured history discarded. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab", 2u), "find fixture");
    s64_editor_document_loaded(&editor);
    require(s64_editor_insert(&editor, 'c'), "complete match with an undoable edit");
    require(editor.history.cursor != 0u, "replace fixture has an undo entry");
    s64_editor_mark_saved(&editor);
    require(s64_editor_find_next(&editor, "abc", 1u), "find selects the match");
    require(s64_editor_has_selection(&editor), "find created a selection");
    fail_document_store = 1u; /* the gap-transfer store faults before any
                               * write lands (the history capture at base
                               * 61440 stays outside the count) */
    require(!s64_editor_replace_selection(&editor, "xyz"),
        "Find/Replace fails on the staged gap move");
    require_untouched_replace_failure(&editor);

    fail_document_store = 2u; /* the gap transfer lands, then the staged
                               * write faults: the original span survives */
    require(!s64_editor_replace_selection(&editor, "xyz"),
        "Find/Replace fails on the staged write");
    require_untouched_replace_failure(&editor);

    /* The intact selection retries cleanly and stays one undoable edit. */
    fail_document_store = 0u;
    require(s64_editor_replace_selection(&editor, "xyz"),
        "replace retry succeeds");
    require_text(&editor, "xyz");
    require(editor.dirty && s64_buffer_cursor(&editor.buffer) == 3u,
        "retry replaces the selection in place");
    require(s64_editor_undo(&editor), "retry is one undoable edit");
    require_text(&editor, "abc");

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

    /* The same fixture through the batched entry point: a lone match with
     * enough free gap stages its replacement before consuming the match, so
     * a fault on the second staged write leaves the second source live. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab ab", 5u), "staged single replacement fixture");
    s64_editor_document_loaded(&editor);
    fail_document_store = 4u; /* Both gap moves and the first staged write
                               * land; the second staged write faults. */
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements)
        == S64_REPLACE_INTERRUPTED && replacements == 1u,
        "interrupted second staged single keeps the first replacement");
    require_text(&editor, "xyz ab");
    require_failed_state(&editor, 4u, 1u, 5u);

    /* The first staged single write faults after its gap move lands: the
     * document survives byte for byte and reports no completed change. */
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer,
        (const unsigned char*)"ab ab", 5u), "first staged single fixture");
    s64_editor_document_loaded(&editor);
    fail_document_store = 2u; /* The gap move lands, then the staged write faults. */
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements)
        == S64_REPLACE_INTERRUPTED && replacements == 0u,
        "faulted first staged single leaves the document unchanged");
    require_text(&editor, "ab ab");
    require_failed_state(&editor, 0u, 1u, 1u);

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)"ab\ncd", 5u),
        "End fixture");
    require(s64_buffer_move_cursor(&editor.buffer, 0u), "End start");
    s64_editor_document_loaded(&editor);
    fail_document_read = 1u;
    s64_editor_end(&editor);
    require(s64_buffer_read_error(&editor.buffer) && editor.line == 2u
        && editor.column == 3u, "failed End scan must not assume a single line");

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

    /* No legal starts in the first window match. The first "ab" straddles
     * its boundary, and the "az" in the next window must survive. */
    {
        char sparse[148], sparse_expected[139];

        memset(sparse, 'z', 127u);
        strcpy(sparse + 127u, "abazabababababababab");
        memset(sparse_expected, 'z', 127u);
        strcpy(sparse_expected + 127u, "XazXXXXXXXX");
        s64_editor_init(&editor);
        require(s64_buffer_append(&editor.buffer, (const unsigned char*)sparse,
            sizeof(sparse) - 1u), "sparse replacement fixture");
        s64_editor_document_loaded(&editor);
        require(s64_editor_replace_all_batched(&editor, "ab", "X", &replacements)
            == S64_REPLACE_OK && replacements == 9u,
            "sparse boundary match survives skipped candidate-free windows");
        require_text(&editor, sparse_expected);
    }

    /* Leave a false positive and the unmatched tail intact between batches. */
    {
        char bulk[166], expected[150];
        memset(bulk, 'z', sizeof(bulk));
        memset(expected, 'z', sizeof(expected));
        for (i = 0u; i < 8u; ++i) {
            memcpy(bulk + 4u * i, "ab", 2u);
            memcpy(bulk + 133u + 4u * i, "ab", 2u);
            expected[3u * i] = expected[125u + 3u * i] = 'Q';
        }
        bulk[62] = expected[54] = 'a';
        expected[149] = 0;
        s64_editor_init(&editor);
        require(s64_buffer_append(&editor.buffer, (const unsigned char*)bulk,
            sizeof(bulk) - 1u), "sparse tail fixture");
        s64_editor_document_loaded(&editor);
        require(s64_editor_replace_all_batched(&editor, "ab", "Q", &replacements)
            == S64_REPLACE_OK && replacements == 16u, "sparse tail count");
        require_text(&editor, expected);
    }

    memcpy(first_batch, expanded, 64u);
    strcpy(first_batch + 64u, source + 48u);
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)source, sizeof(source) - 2u),
        "second staged replacement write-fault fixture");
    s64_editor_document_loaded(&editor);
#ifdef S64_INDEPENDENT_EDITOR
    /* The scan-scratch gap move lands, the first batch commits, then the
     * second staged batch store faults. */
    fail_document_store = 3u;
#else
    fail_document_store = 5u; /* Three gap moves, one committed batch, then a failed write. */
#endif
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 16u, "failed second batch reports only the committed replacements");
    require_text(&editor, first_batch);

    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)source, sizeof(source) - 2u),
        "dense replacement write-fault fixture");
    s64_editor_document_loaded(&editor);
#ifdef S64_INDEPENDENT_EDITOR
    /* The scan-scratch gap move lands, then the first staged batch faults. */
    fail_document_store = 2u;
#else
    fail_document_store = 4u; /* Three gap moves followed by the first staged batch. */
#endif
    require(s64_editor_replace_all_batched(&editor, "ab", "xyz", &replacements) == S64_REPLACE_INTERRUPTED
        && replacements == 0u, "failed staged write reports zero completed replacements");
    require_text(&editor, source);

    require_near_capacity_replace();
    require_full_buffer_range_delete();

    puts("REU editor format fault-injection tests passed");
    return 0;
}
