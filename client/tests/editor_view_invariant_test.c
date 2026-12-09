/* Editor view/cursor invariant test (host, simulated REU).
 *
 * Compiles the production REU editor sources and checks, after every operation:
 *  1. line/column match an independent recount of the document text;
 *  2. a reference wrapped/horizontal renderer starting at view_start places the
 *     cursor exactly at (view_cursor_row, view_cursor_column) within 23 rows.
 *
 * The reference renderer re-derives the wrap rules from wrap.h semantics
 * without using editor.c internals, so view-state bugs surface as failures.
 * It also emulates the ui.c wrap-row cache so the cached-prefix append path
 * is exercised like on the machine.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "editor.h"
#include "clipboard.h"
#include "wrap.h"
#include "platform/reu.h"

#define REF_COLUMNS 40u
#define REF_ROWS 23u

static unsigned char memory[2][65536];
static S64Editor editor;
static S64Clipboard clipboard;
static const char* scenario;
static const char* operation_name;

uint8_t s64_reu_probe(void) { return 1; }
uint16_t s64_reu_probe_banks(void) { return 2; }
uint8_t s64_reu_load(uint8_t bank, uint16_t address, void* target, uint16_t length)
{
    assert(bank < 2 && (unsigned long)address + length <= 65536ul);
    memcpy(target, memory[bank] + address, length);
    return 1;
}
uint8_t s64_reu_store(uint8_t bank, uint16_t address, const void* source, uint16_t length)
{
    assert(bank < 2 && (unsigned long)address + length <= 65536ul);
    memcpy(memory[bank] + address, source, length);
    return 1;
}

/* ---- independent document access straight from simulated REU ---- */

static unsigned int ref_length(void)
{
    return S64_BUFFER_CAPACITY - (editor.buffer.gap_end - editor.buffer.gap_start);
}

static unsigned char ref_char(unsigned int logical)
{
    unsigned int gap_size = editor.buffer.gap_end - editor.buffer.gap_start;
    unsigned int physical = logical < editor.buffer.gap_start
        ? logical : logical + gap_size;
    assert(physical < S64_BUFFER_CAPACITY);
    return memory[0][physical];
}

static void require(bool condition, const char* message)
{
    if (!condition) {
        fprintf(stderr, "FAIL [%s/%s]: %s\n", scenario, operation_name, message);
        exit(1);
    }
}

/* ---- reference wrap renderer (mirrors wrap.h + render_body_wrapped) ---- */

static unsigned char ref_wrap_width(const unsigned char* row, unsigned int count)
{
    unsigned int width = count > REF_COLUMNS ? REF_COLUMNS : count;
    unsigned int i;

    for (i = 0u; i < width; ++i) {
        if (row[i] == '\n') return (unsigned char)i;
    }
    /* row[width] lookahead: valid whenever count == width + 1 is possible.
     * The production renderer reads one byte past the 40 columns. */
    if (count == width) return (unsigned char)width;
    if (row[width] == '\n' || row[width] == ' ') return (unsigned char)width;
    for (i = width; i > 0u; --i) {
        if (row[i - 1u] == ' ') return (unsigned char)i;
    }
    return (unsigned char)width;
}

static unsigned int ref_row_text(unsigned int start, unsigned char* out, unsigned int* count)
{
    unsigned int length = ref_length();
    unsigned int n = 0u;

    while (n < REF_COLUMNS + 1u && start + n < length) {
        out[n] = ref_char(start + n);
        ++n;
    }
    *count = n;
    return start + ref_wrap_width(out, n);
}

/* Next wrapped row start after `start`, mirroring the production renderer's
 * per-row advance (position += col + line_break). */
static unsigned int ref_next_row(unsigned int start)
{
    unsigned char row_text[REF_COLUMNS + 1u];
    unsigned int count;
    unsigned int next = ref_row_text(start, row_text, &count);
    unsigned char col = ref_wrap_width(row_text, count);
    unsigned char line_break =
        col < REF_COLUMNS && col < count && row_text[col] == '\n';
    return next + line_break;
}

/* Emulate ui.c remember_wrapped_rows after a full redraw: cache the rendered
 * viewport row starts so finish_appended_value/advance_wrapped_view exercise
 * the cached-prefix path exactly as on the machine. */
static void simulate_render_cache(void)
{
    unsigned int position = editor.view_start;
    unsigned int starts_cache[REF_ROWS];
    unsigned char rows = 0u;
    unsigned char i;

    for (i = 0u; i < REF_ROWS; ++i) {
        starts_cache[i] = position;
        if (position >= ref_length()) break;
        position = ref_next_row(position);
        ++rows;
    }
    /* The production renderer stops at `position >= length && found`; when the
     * cursor is visible the viewport may end early. Conservatively require a
     * complete 23-row viewport for the cache, like rows == EDITOR_ROWS. */
    if (rows == REF_ROWS) {
        memcpy(s64_wrap_rows, starts_cache, sizeof(starts_cache));
        s64_wrap_cache_length = ref_length();
        s64_wrap_cache_owner = &editor;
    } else {
        s64_wrap_cache_owner = 0;
        s64_wrap_cache_length = ref_length();
    }
}

/* Returns the display row holding the cursor, or -1 when not visible.
 * Also reports the cursor column within that row. */
static int ref_locate_cursor(unsigned int cursor, unsigned char* column)
{
    unsigned int position = editor.view_start;
    unsigned int length = ref_length();
    unsigned char row_text[REF_COLUMNS + 1u];
    unsigned int row;

    for (row = 0u; row < REF_ROWS; ++row) {
        unsigned int count;
        unsigned int next;
        unsigned char col;
        unsigned char line_break;

        next = ref_row_text(position, row_text, &count);
        col = ref_wrap_width(row_text, count);
        line_break = col < REF_COLUMNS && col < count && row_text[col] == '\n';

        if (cursor >= position && cursor - position <= col
            && (cursor - position < col || line_break || col == count)
            && cursor - position < REF_COLUMNS) {
            *column = (unsigned char)(cursor - position);
            return (int)row;
        }

        position = next + line_break;
        if (position >= length) {
            /* Renderer stops after a complete viewport; keep scanning rows the
             * production renderer would still print (blank tail rows). */
            if (cursor >= position) {
                *column = 0u;
                return (int)row + 1 < (int)REF_ROWS ? (int)(row + 1) : -1;
            }
            break;
        }
    }
    return -1;
}

/* ---- horizontal (wrap off) reference renderer ---- */

static int ref_locate_cursor_horizontal(unsigned int cursor, unsigned char* column)
{
    unsigned int line = editor.view_start;
    unsigned int length = ref_length();
    unsigned int row = 0u;

    /* view_start is a logical line start in horizontal mode. */
    while (line > 0u && ref_char(line - 1u) != '\n') --line;

    while (row < REF_ROWS) {
        unsigned int end = line;
        unsigned int display;
        unsigned int offset;

        while (end < length && ref_char(end) != '\n') ++end;

        if (cursor >= line && cursor <= end) {
            offset = cursor - line;
            if (offset >= editor.view_column
                && offset < editor.view_column + REF_COLUMNS) {
                *column = (unsigned char)(offset - editor.view_column);
                return (int)row;
            }
        }

        display = line;
        if (editor.view_column <= end - line) display += editor.view_column;
        else display = end;
        (void)display;

        if (end >= length) {
            if (cursor == length && row + 1u < REF_ROWS) {
                /* Cursor one past the final byte prints on the next blank row
                 * only when that row is within the viewport; production stops
                 * rendering at `end == length` after printing this row. */
            }
            break;
        }
        line = end + 1u;
        ++row;
    }
    return -1;
}

/* ---- invariants ---- */

static void check_position(void)
{
    unsigned int cursor = s64_buffer_cursor(&editor.buffer);
    unsigned int length = ref_length();
    unsigned int i;
    unsigned int line = 1u;
    unsigned int line_start = 0u;

    require(cursor <= length, "cursor within document");
    for (i = 0u; i < cursor; ++i) {
        if (ref_char(i) == '\n') {
            ++line;
            line_start = i + 1u;
        }
    }
    require(editor.line == line, "line matches recount");
    require(editor.column == cursor - line_start + 1u, "column matches recount");
}

static void check_view(void)
{
    unsigned int cursor = s64_buffer_cursor(&editor.buffer);
    unsigned char column = 0xffu;
    int row;

    require(editor.view_start <= ref_length(), "view_start within document");

    if (editor.word_wrap) {
        row = ref_locate_cursor(cursor, &column);
    } else {
        row = ref_locate_cursor_horizontal(cursor, &column);
    }
    if (row < 0
        || (unsigned int)row != editor.view_cursor_row
        || column != editor.view_cursor_column) {
        unsigned int i;
        fprintf(stderr,
            "  detail: cursor=%u view_start=%u vcr=%u vcc=%u ref_row=%d ref_col=%u wrap=%u len=%u\n",
            cursor, editor.view_start, editor.view_cursor_row,
            editor.view_cursor_column, row, column, editor.word_wrap,
            ref_length());
        fprintf(stderr, "  text around view_start: \"");
        for (i = editor.view_start; i < editor.view_start + 90u && i < ref_length(); ++i) {
            unsigned char c = ref_char(i);
            fputc(c == '\n' ? '|' : (c >= 32 && c < 127 ? (int)c : '?'), stderr);
        }
        fprintf(stderr, "\"\n");
    }
    require(row >= 0, "cursor visible from view_start");
    require((unsigned int)row == editor.view_cursor_row, "view_cursor_row matches reference");
    require(column == editor.view_cursor_column, "view_cursor_column matches reference");
}

static void check(const char* op)
{
    operation_name = op;
    check_position();
    check_view();
    simulate_render_cache();
}

/* ---- fixtures and operations ---- */

static void type_text(const char* text)
{
    while (*text != '\0') {
        require(s64_editor_insert(&editor, (unsigned char)*text), "type fixture");
        ++text;
    }
}

static void fixture_words(unsigned int words, unsigned int len)
{
    static char word[64];
    unsigned int i;

    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (i = 0u; i < words; ++i) {
        unsigned int j;
        word[0] = '\0';
        for (j = 0u; j < len; ++j) word[j] = (char)('a' + ((i * 7u + j) % 26u));
        word[len] = '\0';
        type_text(word);
        type_text(" ");
    }
}

static void fixture_long_line(unsigned int size, unsigned int space_every)
{
    unsigned int i;

    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (i = 0u; i < size; ++i) {
        unsigned char c = (unsigned char)('a' + (i % 26u));
        if (space_every && i % space_every == space_every - 1u) c = ' ';
        require(s64_editor_insert(&editor, c), "build long line");
    }
}

static void fixture_grid(unsigned int lines)
{
    unsigned int i;

    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (i = 0u; i < lines; ++i) {
        unsigned int j;
        for (j = 0u; j < 40u; ++j) {
            require(s64_editor_insert(&editor, (unsigned char)('A' + (j % 26u))),
                "build grid");
        }
        require(s64_editor_insert(&editor, '\n'), "build grid newline");
    }
}

static void op(const char* name, void (*fn)(void))
{
    operation_name = name;
    fn();
    check(name);
}

/* operation wrappers so check() can name them */
static void do_left(void) { s64_editor_left(&editor); }
static void do_right(void) { s64_editor_right(&editor); }
static void do_up(void) { s64_editor_up(&editor); }
static void do_down(void) { s64_editor_down(&editor); }
static void do_home(void) { s64_editor_home(&editor); }
static void do_end(void) { s64_editor_end(&editor); }
static void do_page_up(void) { s64_editor_page_up(&editor); }
static void do_page_down(void) { s64_editor_page_down(&editor); }
static void do_word_left(void) { s64_editor_word_left(&editor); }
static void do_word_right(void) { s64_editor_word_right(&editor); }
static void do_backspace(void) { (void)s64_editor_backspace(&editor); }
static void do_delete(void) { (void)s64_editor_delete(&editor); }
static void do_undo(void) { (void)s64_editor_undo(&editor); }
static void do_redo(void) { (void)s64_editor_redo(&editor); }
static void do_toggle_wrap(void) { s64_editor_toggle_word_wrap(&editor); }
static void do_select_all(void) { s64_editor_select_all(&editor); }
static void do_copy(void) { (void)s64_editor_copy(&editor, &clipboard); }
static void do_cut(void) { (void)s64_editor_cut(&editor, &clipboard); }
static void do_paste(void) { (void)s64_editor_paste(&editor, &clipboard); }
static void do_toggle_mark(void) { s64_editor_toggle_mark(&editor); }

static void scenario_typing(void)
{
    scenario = "typing_at_eof";
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    check("empty");
    type_text("the quick brown fox ");
    check("typed phrase");
    for (int i = 0; i < 300; ++i) {
        require(s64_editor_insert(&editor, (unsigned char)('a' + (i % 26u))), "type run");
        check("typed run");
    }
    type_text("\nsecond paragraph with a slightly longer tail so it wraps too\n");
    check("typed paragraphs");
}

static void scenario_wrap_edges(void)
{
    scenario = "wrap_edges";
    fixture_words(200, 5);
    for (int i = 0; i < 60; ++i) op("right", do_right);
    for (int i = 0; i < 60; ++i) op("left", do_left);
    for (int i = 0; i < 30; ++i) op("down", do_down);
    for (int i = 0; i < 30; ++i) op("up", do_up);
    op("home", do_home);
    op("end", do_end);
    op("page down", do_page_down);
    op("page up", do_page_up);
    op("word right", do_word_right);
    op("word left", do_word_left);
}

static void scenario_long_line(void)
{
    scenario = "long_line_no_spaces";
    fixture_long_line(2000, 0);
    for (int i = 0; i < 120; ++i) op("right", do_right);
    for (int i = 0; i < 40; ++i) op("down", do_down);
    for (int i = 0; i < 40; ++i) op("up", do_up);
    op("end", do_end);
    op("home", do_home);
    op("backspace", do_backspace);
    op("type", do_right);

    scenario = "long_line_with_spaces";
    fixture_long_line(2000, 7);
    for (int i = 0; i < 120; ++i) op("right", do_right);
    for (int i = 0; i < 20; ++i) op("word right", do_word_right);
    for (int i = 0; i < 20; ++i) op("word left", do_word_left);
    op("down", do_down);
    op("up", do_up);
}

static void scenario_wrapped_page_up(void)
{
    S64Editor origin;
    S64Editor stepped;
    unsigned int page;
    unsigned int row;

    scenario = "wrapped_page_up";
    fixture_long_line(4000, 7);
    s64_editor_end(&editor);
    s64_editor_toggle_mark(&editor);
    /* Exercise a page already on screen and then movement above that page. */
    for (page = 0; page < 2u; ++page) {
        origin = editor;
        for (row = 0; row < S64_WRAP_ROWS - 1u; ++row) s64_editor_up(&editor);
        stepped = editor;
        editor = origin;
        s64_wrap_cache_owner = 0;
        op("page up", do_page_up);
        require(s64_buffer_cursor(&editor.buffer) == s64_buffer_cursor(&stepped.buffer),
            "Page Up agrees with single-row movement");
        require(editor.view_start == stepped.view_start
            && editor.view_cursor_row == stepped.view_cursor_row
            && editor.view_cursor_column == stepped.view_cursor_column,
            "Page Up preserves the viewport");
        require(editor.selection_anchor == stepped.selection_anchor
            && editor.selection_valid == stepped.selection_valid
            && editor.preferred_column == stepped.preferred_column,
            "Page Up preserves selection and preferred column");
    }
}

static void scenario_long_word_right(void)
{
    static const char prefix[] = "short words: ";
    static const char* const suffixes[] = {"", " -- tail", "  \nnext"};
    static const unsigned char skipped[] = {0u, 4u, 3u};
    S64Editor origin;
    S64Editor reference;
    unsigned int i, suffix, target;

    scenario = "long_word_right";
    for (suffix = 0u; suffix < sizeof(skipped); ++suffix) {
        s64_editor_init(&editor);
        type_text(prefix);
        for (i = 0u; i < 2001u; ++i) {
            require(s64_editor_insert(&editor, 'a'), "build long word");
        }
        type_text(suffixes[suffix]);
        s64_buffer_move_cursor(&editor.buffer, sizeof(prefix) - 1u + 3u);
        s64_editor_recalculate_position(&editor);
        s64_editor_ensure_cursor_visible(&editor);
        s64_editor_toggle_mark(&editor);
        origin = editor;

        target = sizeof(prefix) - 1u + 2001u + skipped[suffix];
        s64_buffer_move_cursor(&editor.buffer, target);
        s64_editor_recalculate_position(&editor);
        s64_editor_ensure_cursor_visible(&editor);
        reference = editor;

        editor = origin;
        op("word right", do_word_right);
        require(s64_buffer_cursor(&editor.buffer) == target, "Word Right exact target");
        require(editor.view_start == reference.view_start
            && editor.view_cursor_row == reference.view_cursor_row
            && editor.view_cursor_column == reference.view_cursor_column,
            "Word Right agrees with full viewport rebuild");
        require(editor.selection_anchor == origin.selection_anchor
            && editor.selection_valid, "Word Right preserves MARK anchor");
    }
}

static void scenario_grid(void)
{
    scenario = "grid_40";
    fixture_grid(60);
    for (int i = 0; i < 40; ++i) op("right", do_right);
    for (int i = 0; i < 20; ++i) op("down", do_down);
    op("end", do_end);
    op("backspace", do_backspace);
    op("delete", do_delete);
    op("undo", do_undo);
    op("redo", do_redo);
}

static void scenario_mid_edits(void)
{
    scenario = "mid_edits";
    fixture_grid(40);
    /* Jump around with point(), then edit where the gap lags the cursor. */
    require(s64_editor_point(&editor, 22u, 5u, 0u), "point bottom row");
    check("pointed bottom");
    require(s64_editor_insert(&editor, 'Z'), "insert after point");
    check("insert after point");
    require(s64_editor_point(&editor, 0u, 0u, 0u), "point top row");
    check("pointed top");
    /* point(0,0,0) targets the top visible row of the scrolled view, not
     * document position 0, so backspace here is a real edit, not a no-op. */
    require(s64_buffer_cursor(&editor.buffer) > 0u, "view top is past document start");
    require(s64_editor_backspace(&editor), "backspace at view top is a real edit");
    require(s64_editor_insert(&editor, 'Y'), "insert at top");
    check("insert at top");
    op("page down", do_page_down);
    op("insert mid", do_right);
    require(s64_editor_insert(&editor, 'Q'), "insert after page down");
    check("insert after page down");
}

static void scenario_selection_clipboard(void)
{
    scenario = "selection";
    fixture_words(100, 6);
    op("select all", do_select_all);
    op("copy", do_copy);
    require(clipboard.length == ref_length(), "copied whole document");
    op("paste", do_paste);
    op("undo", do_undo);
    op("home", do_home);
    op("mark", do_toggle_mark);
    for (int i = 0; i < 50; ++i) op("right-mark", do_right);
    op("cut", do_cut);
    op("paste", do_paste);
    op("undo", do_undo);
}

static void scenario_wrap_toggle(void)
{
    scenario = "wrap_toggle";
    fixture_words(80, 5);
    for (int i = 0; i < 30; ++i) op("right", do_right);
    op("toggle off", do_toggle_wrap);
    for (int i = 0; i < 30; ++i) op("h-right", do_right);
    for (int i = 0; i < 10; ++i) op("h-down", do_down);
    for (int i = 0; i < 10; ++i) op("h-up", do_up);
    op("toggle on", do_toggle_wrap);
    for (int i = 0; i < 30; ++i) op("w-right", do_right);
    op("word left", do_word_left);
    op("end", do_end);
}

static void scenario_newline_bottom(void)
{
    scenario = "newline_at_bottom";
    /* Fill exactly to the viewport bottom, then keep typing. */
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (int row = 0; row < 22; ++row) {
        for (int col = 0; col < 38; ++col) {
            require(s64_editor_insert(&editor, 'x'), "fill");
        }
        require(s64_editor_insert(&editor, '\n'), "fill newline");
        check("filled row");
    }
    for (int i = 0; i < 80; ++i) {
        require(s64_editor_insert(&editor, 'y'), "tail type");
        check("tail typed");
    }
    for (int i = 0; i < 40; ++i) op("backspace", do_backspace);
    for (int i = 0; i < 20; ++i) op("delete", do_delete);
}

static void scenario_goto(void)
{
    scenario = "goto_line";
    fixture_grid(80);
    require(s64_editor_go_to_line(&editor, 80u), "goto last line");
    check("went to last");
    require(s64_editor_go_to_line(&editor, 1u), "goto first line");
    check("went to first");
    require(s64_editor_go_to_line(&editor, 40u), "goto middle line");
    check("went to middle");
    require(s64_editor_insert(&editor, 'G'), "insert after goto");
    check("inserted after goto");
    op("undo", do_undo);
}

static void scenario_goto_across_scan_blocks(void)
{
#ifdef S64_INDEPENDENT_EDITOR
    enum { scan_size = sizeof(s64_editor_scan) };
#else
    enum { scan_size = 159 };
#endif
    unsigned char text[2 * scan_size + 2];

    scenario = "goto_scan_boundaries";
    memset(text, 'x', sizeof(text));
    text[scan_size - 1] = text[scan_size] = '\n';
    text[2 * scan_size] = text[2 * scan_size + 1] = '\n';
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, text, sizeof(text)), "load scan fixture");
    require(s64_buffer_move_cursor(&editor.buffer, scan_size + 1u), "position inside scan fixture");
    require(s64_buffer_insert(&editor.buffer, 'y') && s64_buffer_backspace(&editor.buffer),
        "put the REU gap between scan boundaries");
    s64_editor_document_loaded(&editor);

    require(s64_editor_go_to_line(&editor, 1u), "return to start before scanning");
    require(s64_editor_go_to_line(&editor, 5u), "find empty final line across the gap");
    require(s64_buffer_cursor(&editor.buffer) == sizeof(text), "cursor is on the final line");
    check("final empty line");
    require(!s64_editor_go_to_line(&editor, 6u), "reject line after EOF");
    require(s64_buffer_cursor(&editor.buffer) == sizeof(text), "rejected jump keeps cursor");
    require(s64_editor_go_to_line(&editor, 2u), "find empty line in reverse");
    require(s64_buffer_cursor(&editor.buffer) == scan_size, "cursor is on the second line");
    check("second line");
}

static void scenario_find(void)
{
    scenario = "find_replace";
    fixture_words(60, 6);
    /* The fixture's letters are 'a'+((7i+j)%26), which hits 'q'; from the
     * end-of-document cursor the wrapped search must locate and select it. */
    require(s64_editor_find_next(&editor, "q", 1u), "find locates q");
    require(s64_editor_has_selection(&editor), "find selects the match");
    require(s64_buffer_char_at(&editor.buffer,
            s64_editor_selection_start(&editor)) == 'q',
        "find selection starts at the located q");
    check("after find");
}

static void scenario_find_previous_across_blocks(void)
{
#ifdef S64_INDEPENDENT_EDITOR
    enum { starts_per_read = S64_REU_EDITOR_SCAN_CHUNK };
#else
    enum { starts_per_read = 128 };
#endif
    unsigned char text[512];
    unsigned int last_match = sizeof(text) - 4u - starts_per_read;

    scenario = "find_previous_overlap";
    memset(text, 'x', sizeof(text));
    memcpy(text + 2u, "word", 4u);
    memcpy(text + last_match, "word", 4u);
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, text, sizeof(text)), "load search fixture");
    s64_editor_document_loaded(&editor);

    require(s64_editor_find_previous(&editor, "word", 0u)
        && s64_editor_selection_start(&editor) == last_match,
        "reverse search finds a match that straddles a scan boundary");
    check("last match");
    require(s64_editor_find_previous(&editor, "word", 0u)
        && s64_editor_selection_start(&editor) == 2u, "reverse search finds the earlier match");
    check("first match");
    require(!s64_editor_find_previous(&editor, "word", 0u), "stop at start without wrap");
    require(s64_editor_find_previous(&editor, "word", 1u)
        && s64_editor_selection_start(&editor) == last_match, "reverse search wraps to the end");
    check("wrapped match");
}

static void scenario_join_lines(void)
{
    scenario = "join_lines";
    fixture_grid(30);
    /* Backspace at the start of lines 2..N joins them; each join must keep
     * line/column and view state consistent in the REU build. */
    for (unsigned int target = 30u; target > 1u; --target) {
        require(s64_editor_go_to_line(&editor, target), "goto line for join");
        check("goto for join");
        require(s64_editor_backspace(&editor), "join backspace");
        check("joined line");
    }
    require(s64_buffer_length(&editor.buffer) == 30u * 40u + 1u,
        "all joined but final newline");
    s64_editor_end(&editor);
    check("end of joined document");
    require(s64_editor_backspace(&editor), "delete trailing newline");
    check("trailing newline deleted");

    /* Forward deletion across an internal newline. */
    fixture_grid(4);
    require(s64_editor_go_to_line(&editor, 2u), "goto line 2");
    for (unsigned int i = 0u; i < 40u; ++i) {
        require(s64_editor_delete(&editor), "delete line-2 content");
        check("deleted line-2 content");
    }
    require(s64_editor_delete(&editor), "delete internal newline");
    check("internal newline deleted forward");
}

static void scenario_word_moves(void)
{
    scenario = "word_moves_across_lines";
    fixture_words(120, 5);
    s64_editor_home(&editor);
    for (int i = 0; i < 200; ++i) op("word right", do_word_right);
    for (int i = 0; i < 200; ++i) op("word left", do_word_left);
    op("end", do_end);
    op("word left", do_word_left);
    op("home", do_home);
}

static void scenario_drag_select(void)
{
    scenario = "drag_selection";
    fixture_grid(20);
    require(s64_editor_point(&editor, 5u, 10u, 0u), "anchor click");
    check("anchor");
    for (unsigned char row = 6u; row < 15u; ++row) {
        require(s64_editor_point(&editor, row, 20u, 1u), "drag row");
        check("drag row");
    }
    for (unsigned char row = 14u; row > 5u; --row) {
        require(s64_editor_point(&editor, row, 3u, 1u), "drag back");
        check("drag back");
    }
    require(s64_editor_cut(&editor, &clipboard), "cut dragged selection");
    check("after cut");
    require(s64_editor_paste(&editor, &clipboard), "paste back");
    check("after paste");
}

static void scenario_undo_chain(void)
{
    scenario = "undo_chain";
    fixture_grid(10);
    require(s64_editor_go_to_line(&editor, 5u), "goto 5");
    require(s64_editor_insert(&editor, 'M'), "type M");
    check("typed M");
    for (int i = 0; i < 10; ++i) {
        require(s64_editor_insert(&editor, (unsigned char)('a' + i)), "run");
        check("typed run char");
    }
    require(s64_editor_backspace(&editor), "backspace");
    check("backspaced");
    require(s64_editor_delete(&editor), "delete");
    check("deleted");
    require(s64_editor_undo(&editor), "undo delete");
    check("undo delete");
    require(s64_editor_undo(&editor), "undo backspace");
    check("undo backspace");
    for (int i = 0; i < 3; ++i) {
        require(s64_editor_undo(&editor), "undo run");
        check("undo run");
    }
    require(s64_editor_redo(&editor), "redo run");
    check("redo run");
    require(s64_editor_redo(&editor), "redo run 2");
    check("redo run 2");
}

static void scenario_blank_lines_and_eof(void)
{
    scenario = "blank_lines_eof";
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    type_text("\n\n\nx\n\n");
    check("blank lines typed");
    for (int i = 0; i < 10; ++i) op("up", do_up);
    for (int i = 0; i < 10; ++i) op("down", do_down);
    op("end", do_end);
    op("backspace", do_backspace);
    require(s64_editor_insert(&editor, '\n'), "newline at EOF");
    check("newline at EOF");
    for (int i = 0; i < 50; ++i) {
        require(s64_editor_insert(&editor, 'z'), "tail");
        check("tail typed");
    }
    op("home", do_home);
    op("page down", do_page_down);
    op("page up", do_page_up);
}

static void scenario_hard_wrap_word(void)
{
    scenario = "hard_wrap_word";
    /* One 120-char word: hard-wraps every 40 columns with no spaces. */
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (int i = 0; i < 120; ++i) {
        require(s64_editor_insert(&editor, (unsigned char)('A' + (i % 26u))), "hard word");
        if (i % 40 == 0) check("hard word typed");
    }
    check("hard word complete");
    for (int i = 0; i < 30; ++i) op("down", do_down);
    for (int i = 0; i < 30; ++i) op("up", do_up);
    op("end", do_end);
    op("backspace", do_backspace);
    op("home", do_home);
    op("word right", do_word_right);
}

static void scenario_split_top_wrap(void)
{
    const char first[] = "abcdefghijklmnopqrstuvw abcdefghijklmnopqrstuvwxy\n";
    unsigned int line;

    scenario = "split top wrapped row";
    s64_editor_init(&editor);
    require(s64_buffer_append(&editor.buffer, (const unsigned char*)first, sizeof(first) - 1u),
        "first logical line");
    for (line = 0; line < 32u; ++line) {
        require(s64_buffer_append(&editor.buffer, (const unsigned char*)"row\n", 4u),
            "following lines");
    }
    require(s64_buffer_move_cursor(&editor.buffer, 0u), "start of document");
    s64_editor_document_loaded(&editor);
    op("page down", do_page_down);
    op("down to scroll", do_down);
    op("page up to continuation", do_page_up);
    require(editor.view_start == 24u, "continuation starts the viewport");
    op("right", do_right);
    op("right", do_right);
    require(s64_editor_newline(&editor), "split the logical line");
    check("newline");
    op("up to the shortened line", do_up);
    require(editor.view_start == 0u, "viewport shows the shortened line");
}

int main(void)
{
    /* The harness uses the wrap-row cache symbols from wrap.h but not its
     * width helper; reference it so -Wunused-function stays quiet. */
    (void)&s64_wrap_width;
    scenario_typing();
    scenario_wrap_edges();
    scenario_long_line();
    scenario_wrapped_page_up();
    scenario_long_word_right();
    scenario_grid();
    scenario_mid_edits();
    scenario_selection_clipboard();
    scenario_wrap_toggle();
    scenario_newline_bottom();
    scenario_goto();
    scenario_goto_across_scan_blocks();
    scenario_find();
    scenario_find_previous_across_blocks();
    scenario_join_lines();
    scenario_word_moves();
    scenario_drag_select();
    scenario_undo_chain();
    scenario_blank_lines_and_eof();
    scenario_hard_wrap_word();
    scenario_split_top_wrap();
    printf("ALL VIEW INVARIANTS PASS\n");
    return 0;
}
