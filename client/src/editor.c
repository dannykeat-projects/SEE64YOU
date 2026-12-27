#include "editor.h"
#include "editor_internal.h"
#ifdef S64_NATIVE_WORD_SCAN
#define S64_NATIVE_WRAP_SCAN
#endif
#include "wrap.h"

#include <stdint.h>

#define VIEW_COLUMNS S64_WRAP_COLUMNS
#define VIEW_ROWS S64_WRAP_ROWS

unsigned int s64_wrap_rows[S64_WRAP_ROWS];
unsigned char s64_wrap_resume_row;
const S64Editor* s64_wrap_cache_owner;
#define POSITION_INVALID (S64_BUFFER_CAPACITY + 1u)

#ifdef S64_REU_BUFFER
#ifdef S64_INDEPENDENT_EDITOR
#define S64_EDITOR_SCAN_CHUNK S64_REU_EDITOR_SCAN_CHUNK
#define S64_EDITOR_SEARCH_QUERY_MAX (S64_REU_EDITOR_SCAN_OVERLAP + 1u)
#define editor_scan s64_editor_scan
#else
#define S64_EDITOR_SCAN_CHUNK 128u
#define S64_EDITOR_SEARCH_QUERY_MAX 32u
static unsigned char editor_scan[
    S64_EDITOR_SCAN_CHUNK + S64_EDITOR_SEARCH_QUERY_MAX - 1u
];
#endif
#define S64_CLIPBOARD_TRANSFER_SIZE ((unsigned int)sizeof(editor_scan))
#endif

unsigned int s64_editor_internal_line_start(const S64Buffer* buffer, unsigned int position)
{
#if defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
    return s64_buffer_line_start(buffer, position);
#else
    while (position > 0u) {
        if (s64_buffer_char_at(buffer, position - 1u) == '\n') {
            break;
        }
        --position;
    }
    return position;
#endif
}

static unsigned int line_end(const S64Buffer* buffer, unsigned int position)
{
    return s64_buffer_find_byte(buffer, position, '\n');
}

static unsigned char next_wrapped_row_start(
    const S64Buffer* buffer,
    unsigned int start,
    unsigned int* next
)
{
    unsigned char row[VIEW_COLUMNS + 1u];
    unsigned char count = (unsigned char)s64_buffer_read(buffer, start, row, sizeof(row));
    unsigned char width = s64_wrap_width(row, count);

    if (width == VIEW_COLUMNS || width < count) {
        if (width != VIEW_COLUMNS && row[width] == '\n') ++width;
        *next = start + width;
        return 1u;
    }
    return 0u;
}

#if defined(S64_REU_BUFFER)
/* Walk wrapped rows in editor_scan-sized blocks instead of one 41-byte
 * REU load per row. A row with 41 bytes of lookahead in the block is
 * computed from the block; only the block tail falls back to a single
 * row read. When ring is non-NULL, each accepted row start is recorded
 * exactly as advance_wrapped_view's loop does. Returns the last row
 * start <= position (or start when no row is accepted). */
static unsigned int walk_wrapped_rows(
    const S64Buffer* buffer, unsigned int start, unsigned int position,
    unsigned int* ring, unsigned char* ring_slot, unsigned char* ring_rows)
{
    unsigned int current = start, next, block_start;
    unsigned char offset, count, width;

    while (current < position) {
        block_start = current;
        count = (unsigned char)s64_buffer_read(buffer, block_start, editor_scan,
            sizeof(editor_scan));
        if (count == 0u) break;
        offset = 0u;
        while (offset < count) {
            if ((unsigned int)(count - offset) >= VIEW_COLUMNS + 1u) {
                width = s64_wrap_width(editor_scan + offset, VIEW_COLUMNS + 1u);
                if (width != VIEW_COLUMNS && editor_scan[offset + width] == '\n')
                    ++width;
                next = block_start + offset + width;
                if (next > position) {
                    return block_start + offset;
                }
                if (ring != 0) {
                    if (++(*ring_slot) == VIEW_ROWS) *ring_slot = 0u;
                    ring[*ring_slot] = next;
                    if (*ring_rows < VIEW_ROWS - 1u) ++(*ring_rows);
                }
                current = next;
                offset += width;
                if (offset >= count) break;
            } else {
                /* Tail: not enough lookahead in this block. */
                if (!next_wrapped_row_start(buffer, block_start + offset, &next)
                    || next > position) {
                    return block_start + offset;
                }
                if (ring != 0) {
                    if (++(*ring_slot) == VIEW_ROWS) *ring_slot = 0u;
                    ring[*ring_slot] = next;
                    if (*ring_rows < VIEW_ROWS - 1u) ++(*ring_rows);
                }
                current = next;
                break;
            }
        }
    }
    return current;
}
#endif

static unsigned int wrapped_row_at(
    const S64Buffer* buffer, unsigned int start, unsigned int position
)
{
#if defined(S64_REU_BUFFER)
    return walk_wrapped_rows(buffer, start, position, 0, 0, 0);
#else
    unsigned int next;
    while (start < position && next_wrapped_row_start(buffer, start, &next)
        && next <= position) {
        start = next;
    }
    return start;
#endif
}

static unsigned int wrapped_cursor_end(const S64Buffer* buffer, unsigned int start)
{
    unsigned char row[VIEW_COLUMNS + 1u];
    unsigned char count = (unsigned char)s64_buffer_read(buffer, start, row, sizeof(row));
    unsigned char width = s64_wrap_width(row, count);

    if (width == VIEW_COLUMNS || (width < count && row[width] != '\n')) --width;
    return start + width;
}

static unsigned int previous_wrapped_row_start(
    const S64Buffer* buffer,
    unsigned int start
)
{
    if (start == 0u) {
        return 0u;
    }

    --start;
    return wrapped_row_at(buffer, s64_editor_internal_line_start(buffer, start), start);
}

static unsigned int previous_word_start(const S64Editor* editor, unsigned int position);

#ifdef S64_NATIVE_WORD_SCAN
unsigned char __fastcall__ s64_editor_word_scan(unsigned int packed);
#else
static unsigned char is_word_char(unsigned char value)
{
#if defined(__CC65__) && defined(S64_NATIVE_PETSCII)
    /* Native PETSCII letter cases differ only in bit 7. Digits and
     * underscore must keep their exact values. */
    return (unsigned char)((value & 0x7fu) - 0x41u) < 26u
        || (unsigned char)(value - '0') < 10u || value == '_';
#else
    return (value >= 'A' && value <= 'Z')
        || (value >= 'a' && value <= 'z')
        || (value >= '0' && value <= '9')
        || value == '_';
#endif
}
#endif

void s64_editor_internal_reset_preferred_column(S64Editor* editor)
{
    editor->preferred_column_valid = 0u;
}

void s64_editor_internal_history_state(const S64Editor* editor, S64HistoryState* state)
{
    state->cursor = s64_buffer_cursor(&editor->buffer);
    state->selection_anchor = editor->selection_anchor;
    state->selection_valid = editor->selection_valid;
    state->mark_mode = editor->mark_mode;
}

unsigned char s64_editor_internal_history_begin(
    S64Editor* editor,
    unsigned int start,
    unsigned int end
)
{
    S64HistoryState before;

    s64_editor_internal_history_state(editor, &before);
    return (unsigned char)s64_history_capture(
        &editor->history,
        &editor->buffer,
        start,
        end,
        &before,
        editor->dirty
    );
}

void s64_editor_internal_history_commit(
    S64Editor* editor,
    unsigned int current_length,
    unsigned char coalesce_insert,
    unsigned char captured
)
{
    S64HistoryState after;

    if (!captured) {
        return;
    }

    s64_editor_internal_history_state(editor, &after);
    s64_history_commit(
        &editor->history,
        current_length,
        &after,
        coalesce_insert
    );
}

void s64_editor_internal_restore_history_state(
    S64Editor* editor,
    const S64HistoryState* state
)
{
    s64_buffer_move_cursor(&editor->buffer, state->cursor);
    editor->selection_anchor = state->selection_anchor;
    editor->selection_valid = state->selection_valid;
    editor->mark_mode = state->mark_mode;
    s64_editor_internal_reset_preferred_column(editor);
    editor->position_cursor = POSITION_INVALID;
    s64_editor_recalculate_position(editor);
    s64_editor_ensure_cursor_visible(editor);
}

#if defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (push, "CODE")
#endif
static unsigned char reuse_wrapped_prefix(S64Editor* editor, unsigned int* starts)
{
    if (s64_wrap_cache_owner != editor || s64_wrap_rows[0] != editor->view_start) return 0u;
    memcpy(starts, s64_wrap_rows, (s64_wrap_resume_row + 1u) * sizeof(starts[0]));
    editor->local_edit = S64_EDIT_REDRAW_CACHED_TAIL;
    return s64_wrap_resume_row;
}
#if defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (pop)
#endif

/* Keep the last screenful of row starts while wrapping forward. A known
 * target row verifies alignment when the old viewport may have reflowed. */
static unsigned char advance_wrapped_view(
    S64Editor* editor, unsigned int target, unsigned char require_exact_row)
{
    unsigned int starts[VIEW_ROWS];
#if defined(S64_REU_BUFFER)
    unsigned int position = editor->view_start;
#else
    unsigned int position = editor->view_start, next;
#endif
    unsigned char slot, rows;

    starts[0] = position;
    slot = rows = reuse_wrapped_prefix(editor, starts);
    position = starts[slot];
#if defined(S64_REU_BUFFER)
    position = walk_wrapped_rows(&editor->buffer, position, target, starts, &slot, &rows);
#else
    while (position < target
        && next_wrapped_row_start(&editor->buffer, position, &next) && next <= target) {
        position = next;
        if (++slot == VIEW_ROWS) slot = 0u;
        starts[slot] = position;
        if (rows < VIEW_ROWS - 1u) ++rows;
    }
#endif
    if ((require_exact_row && position != target) || target - position >= VIEW_COLUMNS) {
        return 0u;
    }
    if (rows < VIEW_ROWS - 1u || ++slot == VIEW_ROWS) slot = 0u;
    editor->view_start = starts[slot];
    editor->view_cursor_row = rows;
    editor->view_cursor_column = (unsigned char)(target - position);
    return 1u;
}

static void record_content_edit(S64Editor* editor)
{
    editor->local_edit = 0u;
    editor->dirty = 1u;
    editor->selection_anchor = s64_buffer_cursor(&editor->buffer);
    editor->selection_valid = 0u;
    editor->mark_mode = 0u;
    s64_editor_internal_reset_preferred_column(editor);
}

static void finish_edit(S64Editor* editor, unsigned char same_line)
{
    unsigned int line = editor->line;
    unsigned int old_cursor = editor->position_cursor;
    unsigned char old_column = editor->view_cursor_column;
    unsigned char continuation = editor->column - 1u != old_column;
    unsigned int start, cursor, changed, length;
    unsigned char row[VIEW_COLUMNS + 1u];
    unsigned char width, count, complete;

    s64_wrap_cache_owner = 0;
    record_content_edit(editor);
    s64_editor_recalculate_position(editor);

    if (same_line && editor->word_wrap && line == editor->line
        && old_cursor != POSITION_INVALID && old_cursor >= old_column) {
        start = old_cursor - old_column;
        cursor = editor->selection_anchor;
        changed = cursor < old_cursor ? cursor : old_cursor;
        if (changed >= start && cursor - start < VIEW_COLUMNS) {
            count = (unsigned char)s64_buffer_read(&editor->buffer, start, row, sizeof(row));
            /* A space in the unchanged prefix of a continuation row
             * separates this edit from the word at the previous wrap. */
            if (!continuation || (changed - start <= count
                && memchr(row, ' ', changed - start))) {
                width = s64_wrap_width(row, count);
                length = s64_buffer_length(&editor->buffer);
                complete = start + width == length || (width < count && row[width] == '\n');
                if (cursor - start < width || (cursor - start == width && complete)) {
                    editor->view_cursor_column = (unsigned char)(cursor - start);
                    /* Allow for the one byte a deletion could have removed. */
                    editor->local_edit = !continuation && complete && width < VIEW_COLUMNS - 1u
                        ? S64_EDIT_REDRAW_ROW : S64_EDIT_REDRAW_TAIL;
                    return;
                }
            }
        }
    }
    cursor = editor->selection_anchor;
    changed = cursor < old_cursor ? cursor : old_cursor;
    /* The first visible row and its preceding wrap cannot depend on
     * edits beyond the first row's lookahead. This also covers multiline paste. */
    if (same_line && editor->word_wrap && old_cursor != POSITION_INVALID
        && changed >= editor->view_start + VIEW_COLUMNS + 1u
        && advance_wrapped_view(editor, cursor, 0u)) {
        return;
    }
    s64_editor_ensure_cursor_visible(editor);
}

#define finish_content_edit(editor) finish_edit(editor, 0u)

static void finish_appended_value(S64Editor* editor, unsigned char value)
{
    unsigned int next_view_start;

    record_content_edit(editor);

    if (value == '\n') {
        ++editor->line;
        editor->column = 1u;
    } else {
        ++editor->column;
    }
    editor->position_cursor = editor->selection_anchor;

    if (!editor->word_wrap || (value != '\n'
        && (editor->view_cursor_column >= VIEW_COLUMNS - 1u
            || (editor->view_cursor_column == 0u && editor->column > 2u)))) {
        /* At EOF, a character past the visible prefix's lookahead
         * cannot change where the viewport begins to wrap. */
        if (!editor->word_wrap
            || editor->position_cursor <= editor->view_start + VIEW_COLUMNS + 1u
            || !advance_wrapped_view(editor, editor->position_cursor, 0u)) {
            s64_editor_ensure_cursor_visible(editor);
        }
        return;
    }

    if (value == '\n') {
        ++editor->view_cursor_row;
        editor->view_cursor_column = 0u;
    } else {
        ++editor->view_cursor_column;
    }

    if (editor->view_cursor_row >= VIEW_ROWS
        && next_wrapped_row_start(
            &editor->buffer,
            editor->view_start,
            &next_view_start
        )) {
        editor->view_start = next_view_start;
        editor->view_cursor_row = VIEW_ROWS - 1u;
    }
}

static int text_length(const char* text, unsigned int* length)
{
    unsigned int i = 0u;

    while (text[i] != '\0') {
        if (i >= S64_BUFFER_CAPACITY) {
            return 0;
        }
        ++i;
    }

    *length = i;
    return 1;
}

static unsigned char matches_at(
    const S64Buffer* buffer,
    unsigned int position,
    const char* query,
    unsigned int query_length
)
{
    unsigned int i;
    unsigned int length = s64_buffer_length(buffer);

    if (query_length == 0u || position > length || query_length > length - position) {
        return 0u;
    }

    for (i = 0u; i < query_length; ++i) {
        if (s64_buffer_char_at(buffer, position + i) != (unsigned char)query[i]) {
            return 0u;
        }
    }

    return 1u;
}

static int find_forward_position(
    const S64Buffer* buffer,
    const char* query,
    unsigned int query_length,
    unsigned int start,
    unsigned int* found
)
{
    unsigned int position;
    unsigned int length = s64_buffer_length(buffer);
    unsigned int last;

    if (query_length == 0u || query_length > length) {
        return 0;
    }

    last = length - query_length;
    if (start > last) {
        return 0;
    }

#ifdef S64_REU_BUFFER
    if (query_length <= S64_EDITOR_SEARCH_QUERY_MAX) {
        position = start;
        while (position <= last) {
            unsigned int starts = last - position + 1u;
            unsigned int read_count;
            const unsigned char* match;
            const unsigned char* end;

            if (starts > S64_EDITOR_SCAN_CHUNK) {
                starts = S64_EDITOR_SCAN_CHUNK;
            }
            read_count = starts + query_length - 1u;
            if (s64_buffer_read(
                    buffer,
                    position,
                    editor_scan,
                    read_count
                ) != read_count) {
                return 0;
            }

            end = editor_scan + starts;
            match = editor_scan;
            while ((match = memchr(match, (unsigned char)query[0], end - match)) != 0) {
                if (query_length == 1u || memcmp(match, query, query_length) == 0) {
                    *found = position + (unsigned int)(match - editor_scan);
                    return 1;
                }
                ++match;
            }
            position += starts;
        }
        return 0;
    }
#endif

    for (position = start; position <= last; ++position) {
        if (matches_at(buffer, position, query, query_length)) {
            *found = position;
            return 1;
        }
    }

    return 0;
}

#if defined(__CC65__) && defined(S64_REU_BUFFER)
#pragma register-vars (push, on)
#endif
static int find_backward_position(
    const S64Buffer* buffer,
    const char* query,
    unsigned int query_length,
    unsigned int before,
    unsigned int* found
)
{
    unsigned int position;
    unsigned int length = s64_buffer_length(buffer);

    if (query_length == 0u || query_length > length || before < query_length) {
        return 0;
    }

    position = before - query_length;
    if (position > length - query_length) {
        position = length - query_length;
    }

#ifdef S64_REU_BUFFER
    if (query_length <= S64_EDITOR_SEARCH_QUERY_MAX) {
        register unsigned char first = (unsigned char)query[0];

        for (;;) {
            unsigned int block_start = position >= S64_EDITOR_SCAN_CHUNK - 1u
                ? position - (S64_EDITOR_SCAN_CHUNK - 1u)
                : 0u;
            unsigned int starts = position - block_start + 1u;
            unsigned int read_count = starts + query_length - 1u;
            register unsigned char i = (unsigned char)starts;

            if (s64_buffer_read(
                    buffer,
                    block_start,
                    editor_scan,
                    read_count
                ) != read_count) {
                return 0;
            }

            while (i != 0u) {
                --i;
                if (editor_scan[i] == first
                    && (query_length == 1u || memcmp(editor_scan + i, query, query_length) == 0)) {
                    *found = block_start + i;
                    return 1;
                }
            }

            if (block_start == 0u) {
                break;
            }
            position = block_start - 1u;
        }
        return 0;
    }
#endif

    for (;;) {
        if (matches_at(buffer, position, query, query_length)) {
            *found = position;
            return 1;
        }
        if (position == 0u) {
            break;
        }
        --position;
    }

    return 0;
}
#if defined(__CC65__) && defined(S64_REU_BUFFER)
#pragma register-vars (pop)
#endif

static void select_range(S64Editor* editor, unsigned int start, unsigned int length)
{
    s64_history_break_coalesce(&editor->history);
    editor->selection_anchor = start;
    s64_buffer_move_cursor(&editor->buffer, start + length);
    editor->selection_valid = length != 0u;
    editor->mark_mode = 0u;
    s64_editor_internal_reset_preferred_column(editor);
    s64_editor_recalculate_position(editor);
    s64_editor_ensure_cursor_visible(editor);
}


static unsigned int preferred_column(S64Editor* editor, unsigned int cursor, unsigned int start)
{
    if (!editor->preferred_column_valid) {
        editor->preferred_column = cursor - start;
        editor->preferred_column_valid = 1u;
    }

    return editor->preferred_column;
}

unsigned char s64_editor_has_selection(const S64Editor* editor)
{
    return editor->selection_valid
        && editor->selection_anchor != s64_buffer_cursor(&editor->buffer);
}

unsigned int s64_editor_selection_start(const S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    return editor->selection_anchor < cursor ? editor->selection_anchor : cursor;
}

unsigned int s64_editor_selection_end(const S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    return editor->selection_anchor > cursor ? editor->selection_anchor : cursor;
}

void s64_editor_clear_selection(S64Editor* editor)
{
    s64_history_break_coalesce(&editor->history);
    editor->selection_anchor = s64_buffer_cursor(&editor->buffer);
    editor->selection_valid = 0u;
    editor->mark_mode = 0u;
}

static void update_selection_after_move(S64Editor* editor)
{
    if (editor->mark_mode) {
        editor->selection_valid = editor->selection_anchor
            != s64_buffer_cursor(&editor->buffer);
    } else {
        editor->selection_valid = 0u;
        editor->selection_anchor = s64_buffer_cursor(&editor->buffer);
    }
}

static int delete_selection(S64Editor* editor)
{
    unsigned int start;
    unsigned int end;

    if (!s64_editor_has_selection(editor)) {
        return 0;
    }

    start = s64_editor_selection_start(editor);
    end = s64_editor_selection_end(editor);

    if (!s64_buffer_delete_range(&editor->buffer, start, end)) {
        return 0;
    }

    editor->selection_anchor = start;
    editor->selection_valid = 0u;
    s64_editor_internal_reset_preferred_column(editor);
    editor->mark_mode = 0u;
    editor->dirty = 1u;
    editor->position_cursor = POSITION_INVALID;
    s64_editor_recalculate_position(editor);
    s64_editor_ensure_cursor_visible(editor);
    return 1;
}

void s64_editor_init(S64Editor* editor)
{
    s64_wrap_cache_owner = 0;
    s64_buffer_init(&editor->buffer);
    s64_history_init(&editor->history);
    editor->view_start = 0u;
    editor->view_column = 0u;
    editor->line = 1u;
    editor->column = 1u;
    editor->position_cursor = 0u;
    editor->local_edit = 0u;
    editor->selection_anchor = 0u;
    editor->preferred_column = 0u;
    editor->view_cursor_row = 0u;
    editor->view_cursor_column = 0u;
    editor->selection_valid = 0u;
    editor->preferred_column_valid = 0u;
    editor->mark_mode = 0u;
    editor->dirty = 0u;
    editor->insert_mode = 1u;
    editor->word_wrap = 1u;
}

void s64_editor_document_loaded(S64Editor* editor)
{
    s64_history_reset(&editor->history);
    editor->view_start = 0u;
    editor->view_column = 0u;
    editor->line = 1u;
    editor->column = 1u;
    editor->position_cursor = 0u;
    editor->selection_anchor = s64_buffer_cursor(&editor->buffer);
    editor->preferred_column = 0u;
    editor->view_cursor_row = 0u;
    editor->view_cursor_column = 0u;
    editor->selection_valid = 0u;
    editor->preferred_column_valid = 0u;
    editor->mark_mode = 0u;
    editor->dirty = 0u;
    s64_editor_recalculate_position(editor);
    s64_editor_ensure_cursor_visible(editor);
}

void s64_editor_mark_saved(S64Editor* editor)
{
    editor->dirty = 0u;
    s64_history_mark_saved(&editor->history);
}

static int finish_history_result(
    S64Editor* editor,
    const S64HistoryState* state,
    signed char result
)
{
    if (result == 0) return 0;
    if (result < 0) {
        editor->position_cursor = POSITION_INVALID;
        finish_content_edit(editor);
        return 0;
    }

    s64_editor_internal_restore_history_state(editor, state);
    return 1;
}

int s64_editor_undo(S64Editor* editor)
{
    S64HistoryState state;
    signed char result = (signed char)s64_history_undo(
        &editor->history, &editor->buffer, &state, &editor->dirty);
    return finish_history_result(editor, &state, result);
}

int s64_editor_redo(S64Editor* editor)
{
    S64HistoryState state;
    signed char result = (signed char)s64_history_redo(
        &editor->history, &editor->buffer, &state, &editor->dirty);
    return finish_history_result(editor, &state, result);
}

void s64_editor_recalculate_position(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int position = editor->position_cursor;
    unsigned int line = editor->line;
    unsigned int column = editor->column;
    unsigned char value;

    if (position == POSITION_INVALID) {
        position = 0u;
        line = 1u;
        column = 1u;
    }

#ifdef S64_REU_BUFFER
    while (position < cursor) {
        unsigned int count = cursor - position;
        const unsigned char* next = editor_scan;
        const unsigned char* newline;

        /* Newline counting needs no query overlap, so the whole scan array
         * can be read per transfer. */
        if (count > sizeof(editor_scan)) {
            count = (unsigned int)sizeof(editor_scan);
        }
        if (s64_buffer_read(
                &editor->buffer,
                position,
                editor_scan,
                count
            ) != count) {
            value = s64_buffer_char_at(&editor->buffer, position);
            if (value == '\n') {
                ++line;
                column = 1u;
            } else {
                ++column;
            }
            ++position;
            continue;
        }

        while ((newline = memchr(next, '\n', editor_scan + count - next)) != 0) {
            ++line;
            column = 1u;
            next = newline + 1u;
        }
        column += (unsigned int)(editor_scan + count - next);
        position += count;
    }
#else
    while (position < cursor) {
        value = s64_buffer_char_at(&editor->buffer, position);
        if (value == '\n') {
            ++line;
            column = 1u;
        } else {
            ++column;
        }
        ++position;
    }
#endif

    if (position > cursor) {
        if (position - cursor < column) {
            column -= position - cursor;
        } else {
            while (position > cursor) {
                --position;
                if (s64_buffer_char_at(&editor->buffer, position) == '\n' && line > 1u) {
                    --line;
                }
            }
            column = cursor - s64_editor_internal_line_start(&editor->buffer, cursor) + 1u;
        }
    }

    editor->line = line;
    editor->column = column;
    editor->position_cursor = cursor;
}

void s64_editor_ensure_cursor_visible(S64Editor* editor)
{
    unsigned int i;
    unsigned int row = 0u;
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int cursor_column = editor->column - 1u;
    unsigned int cursor_start = cursor - cursor_column;

    s64_wrap_cache_owner = 0;
    if (editor->word_wrap) {
        unsigned int cursor_row_start = wrapped_row_at(
            &editor->buffer, cursor_start, cursor);
        unsigned int previous;

        editor->view_column = 0u;

        if (cursor_row_start < editor->view_start) {
            editor->view_start = cursor_row_start;
            editor->view_cursor_row = 0u;
            editor->view_cursor_column = (unsigned char)(cursor - cursor_row_start);
            return;
        }

        if (advance_wrapped_view(editor, cursor_row_start, 1u)) {
            editor->view_cursor_column = (unsigned char)(cursor - cursor_row_start);
            return;
        }

        /* Rebuild from the logical line using the same bounded ring as
         * forward navigation. */
        editor->view_start = cursor_start;
        editor->view_cursor_row = 0u;
        (void)advance_wrapped_view(editor, cursor_row_start, 1u);
        for (row = editor->view_cursor_row + 1u; row < VIEW_ROWS; ++row) {
            previous = previous_wrapped_row_start(
                &editor->buffer,
                editor->view_start
            );
            if (previous == editor->view_start) {
                break;
            }
            editor->view_start = previous;
            ++editor->view_cursor_row;
        }
        editor->view_cursor_column = (unsigned char)(cursor - cursor_row_start);
        return;
    }

    if (cursor < editor->view_start) {
        editor->view_start = cursor_start;
    } else {
        for (i = editor->view_start; i < cursor_start; ++i) {
            if (s64_buffer_char_at(&editor->buffer, i) == '\n') {
                ++row;
                if (row >= VIEW_ROWS) {
                    editor->view_start = cursor_start;
                    row = 0u;
                    break;
                }
            }
        }
    }

    if (cursor_column < editor->view_column) {
        editor->view_column = cursor_column;
    } else if (cursor_column >= editor->view_column + VIEW_COLUMNS) {
        editor->view_column = cursor_column - (VIEW_COLUMNS - 1u);
    }
    editor->view_cursor_row = (unsigned char)row;
    editor->view_cursor_column = (unsigned char)(cursor_column - editor->view_column);
}

static int editor_insert_value(
    S64Editor* editor,
    unsigned char value,
    unsigned char coalesce_insert
)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int length = s64_buffer_length(&editor->buffer);
    unsigned int start = cursor;
    unsigned int end = cursor;
    unsigned char had_selection = s64_editor_has_selection(editor);
    unsigned char appended = !had_selection && cursor == length;
    unsigned char captured;
    S64HistoryState after;

    if (editor->insert_mode
        && !had_selection
        && s64_buffer_free(&editor->buffer) == 0u) {
        return 0;
    }

    if (coalesce_insert
        && editor->insert_mode
        && !had_selection
        && s64_history_can_extend_insert(&editor->history, cursor)) {
        if (!s64_buffer_insert(&editor->buffer, value)) {
            return 0;
        }

        if (appended) {
            finish_appended_value(editor, value);
        } else {
            finish_edit(editor, 1u);
        }
        s64_editor_internal_history_state(editor, &after);
        s64_history_extend_insert(&editor->history, &after);
        return 1;
    }

    if (had_selection) {
        start = s64_editor_selection_start(editor);
        end = s64_editor_selection_end(editor);
        if (!editor->insert_mode && end < length) {
            ++end;
        }
    } else if (!editor->insert_mode && cursor < length) {
        end = cursor + 1u;
    }

    captured = s64_editor_internal_history_begin(editor, start, end);

    if (!(start < end
        ? s64_buffer_replace_with_byte(&editor->buffer, start, end, value)
        : s64_buffer_insert(&editor->buffer, value))) {
        if (captured) {
            s64_history_reset(&editor->history);
        }
        return 0;
    }

    if (appended) {
        finish_appended_value(editor, value);
    } else {
        if (had_selection) {
            editor->position_cursor = POSITION_INVALID;
        }
        finish_edit(editor, !had_selection && editor->insert_mode && value != '\n');
    }
    s64_editor_internal_history_commit(
        editor,
        1u,
        (unsigned char)(coalesce_insert && editor->insert_mode && !had_selection),
        captured
    );
    return 1;
}

int s64_editor_insert(S64Editor* editor, unsigned char value)
{
    return editor_insert_value(editor, value, 1u);
}

int s64_editor_newline(S64Editor* editor)
{
    return editor_insert_value(editor, '\n', 0u);
}

int s64_editor_backspace(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int start;
    unsigned int end;
    unsigned char captured;
    unsigned char same_line = editor->column > 1u;

    editor->local_edit = 0u;
    if (s64_editor_has_selection(editor)) {
        start = s64_editor_selection_start(editor);
        end = s64_editor_selection_end(editor);
        captured = s64_editor_internal_history_begin(editor, start, end);
        if (!delete_selection(editor)) {
            return 0;
        }
        s64_editor_internal_history_commit(editor, 0u, 0u, captured);
        return 1;
    }

    if (cursor == 0u) {
        return 0;
    }

    captured = s64_editor_internal_history_begin(editor, cursor - 1u, cursor);
    if (!same_line) {
        s64_buffer_move_cursor(&editor->buffer, cursor - 1u);
        s64_editor_recalculate_position(editor);
        s64_buffer_move_cursor(&editor->buffer, cursor);
    }
    if (!s64_buffer_backspace(&editor->buffer)) {
        if (captured) s64_history_reset(&editor->history);
        return 0;
    }
    finish_edit(editor, same_line);
    s64_editor_internal_history_commit(editor, 0u, 0u, captured);
    return 1;
}

int s64_editor_delete_previous_word(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int start;
    unsigned char captured;

    if (s64_editor_has_selection(editor)) return s64_editor_backspace(editor);
    if (!cursor) return 0;
    start = previous_word_start(editor, cursor);
    s64_history_break_coalesce(&editor->history);
    captured = s64_editor_internal_history_begin(editor, start, cursor);
    if (!s64_buffer_delete_range(&editor->buffer, start, cursor)) {
        if (captured) s64_history_reset(&editor->history);
        return 0;
    }
    if (cursor - start >= editor->column) {
        editor->position_cursor = POSITION_INVALID;
    }
    finish_content_edit(editor);
    s64_editor_internal_history_commit(editor, 0u, 0u, captured);
    return 1;
}

int s64_editor_delete(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int start;
    unsigned int end;
    unsigned char captured;
    unsigned char same_line;

    editor->local_edit = 0u;

    if (s64_editor_has_selection(editor)) {
        start = s64_editor_selection_start(editor);
        end = s64_editor_selection_end(editor);
        captured = s64_editor_internal_history_begin(editor, start, end);
        if (!delete_selection(editor)) {
            return 0;
        }
        s64_editor_internal_history_commit(editor, 0u, 0u, captured);
        return 1;
    }

    if (cursor >= s64_buffer_length(&editor->buffer)) {
        return 0;
    }

    same_line = s64_buffer_char_at(&editor->buffer, cursor) != '\n';
    captured = s64_editor_internal_history_begin(editor, cursor, cursor + 1u);
    if (!s64_buffer_delete(&editor->buffer)) {
        if (captured) {
            s64_history_reset(&editor->history);
        }
        return 0;
    }

    finish_edit(editor, same_line);
    s64_editor_internal_history_commit(editor, 0u, 0u, captured);
    return 1;
}

/* Navigation leaves the text unchanged, so the viewport start is still a
 * valid wrap boundary. Avoid rewrapping the entire logical line for a key. */
static void refresh_navigation_view(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    s64_wrap_cache_owner = 0;
    if (!editor->word_wrap || cursor < editor->view_start
        || !advance_wrapped_view(editor, cursor, 0u)) {
        s64_editor_ensure_cursor_visible(editor);
    }
}

static unsigned int wrapped_navigation_row(const S64Editor* editor, unsigned int cursor)
{
    unsigned int start = cursor - (editor->column - 1u);

    if (editor->position_cursor == cursor) return cursor - editor->view_cursor_column;
    if (editor->view_start > start && editor->view_start <= cursor) {
        start = editor->view_start;
    }
    return wrapped_row_at(&editor->buffer, start, cursor);
}

static void step_cursor(S64Editor* editor, unsigned int cursor, unsigned int next)
{
    unsigned int row_start = 0u;
    unsigned char same_row = 0u;

    if (editor->word_wrap && editor->position_cursor == cursor) {
        row_start = cursor - editor->view_cursor_column;
        same_row = next < cursor ? next >= row_start
            : next <= wrapped_cursor_end(&editor->buffer, row_start);
    }
    s64_buffer_move_cursor(&editor->buffer, next);
    s64_editor_recalculate_position(editor);
    s64_editor_internal_reset_preferred_column(editor);
    update_selection_after_move(editor);
    if (same_row) {
        editor->view_cursor_column = (unsigned char)(next - row_start);
    } else {
        refresh_navigation_view(editor);
    }
}

void s64_editor_left(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    s64_history_break_coalesce(&editor->history);

    if (cursor > 0u) {
        step_cursor(editor, cursor, cursor - 1u);
    }
}

void s64_editor_right(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    s64_history_break_coalesce(&editor->history);

    if (cursor < s64_buffer_length(&editor->buffer)) {
        step_cursor(editor, cursor, cursor + 1u);
    }
}

static void move_wrapped_vertical(S64Editor* editor, unsigned int row,
    unsigned int end, unsigned int column, unsigned char down)
{
    unsigned int cursor = row + column;
    unsigned char known = editor->position_cursor == s64_buffer_cursor(&editor->buffer);
    unsigned char view_row = editor->view_cursor_row;

    if (cursor > end) cursor = end;
    s64_buffer_move_cursor(&editor->buffer, cursor);
    s64_editor_recalculate_position(editor);
    update_selection_after_move(editor);
    if (known) {
        if (down) {
            if (view_row < VIEW_ROWS - 1u) ++view_row;
            else if (!next_wrapped_row_start(&editor->buffer, editor->view_start, &editor->view_start))
                goto rebuild;
        } else if (view_row && row >= editor->view_start) {
            --view_row;
        } else {
            editor->view_start = row;
            view_row = 0u;
        }
        editor->view_cursor_row = view_row;
        editor->view_cursor_column = (unsigned char)(cursor - row);
        return;
    }
rebuild:
    refresh_navigation_view(editor);
}

static void move_page(S64Editor* editor, void (*step)(S64Editor*));

#ifdef __CC65__
#pragma register-vars (push, on)
#endif
static void editor_up(register S64Editor* editor, unsigned char page)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int current_start;
    unsigned int previous_end;
    unsigned int previous_start;
    unsigned int desired_column;
    unsigned int line_start;
    unsigned int current_row;
    unsigned int previous_row;

    s64_history_break_coalesce(&editor->history);

    if (editor->word_wrap) {
        line_start = cursor - (editor->column - 1u);
        current_row = wrapped_navigation_row(editor, cursor);

        if (current_row == 0u) return;

        desired_column = preferred_column(editor, cursor, current_row);
        if (page) {
            previous_row = current_row;
            if (editor->position_cursor == cursor) {
                if (editor->view_cursor_row == VIEW_ROWS - 1u) {
                    previous_row = editor->view_start;
                } else if (current_row - line_start >= 1024u) {
                    /* One forward pass keeps the preceding row starts
                     * when the page stays inside this logical line. */
                    previous_start = editor->view_start;
                    editor->view_start = line_start;
                    s64_wrap_cache_owner = 0;
                    if (advance_wrapped_view(editor, current_row, 1u)) {
                        previous_row = editor->view_start;
                    } else {
                        editor->view_start = previous_start;
                    }
                }
            }
            if (previous_row == current_row) {
                move_page(editor, s64_editor_up);
                return;
            }
            editor->view_cursor_row = 0u;
        } else if (current_row > line_start) {
            if (editor->view_start > line_start && editor->view_start < current_row)
                line_start = editor->view_start;
            previous_row = wrapped_row_at(&editor->buffer, line_start, current_row - 1u);
        } else {
            previous_row = previous_wrapped_row_start(&editor->buffer, current_row);
        }
        previous_end = wrapped_cursor_end(&editor->buffer, previous_row);
        move_wrapped_vertical(editor, previous_row, previous_end, desired_column, 0u);
        return;
    }

    if (page) {
        move_page(editor, s64_editor_up);
        return;
    }
    current_start = s64_editor_internal_line_start(&editor->buffer, cursor);
    if (current_start == 0u) {
        return;
    }

    desired_column = preferred_column(editor, cursor, current_start);
    previous_end = current_start - 1u;
    previous_start = s64_editor_internal_line_start(&editor->buffer, previous_end);

    if (previous_start + desired_column > previous_end) {
        s64_buffer_move_cursor(&editor->buffer, previous_end);
    } else {
        s64_buffer_move_cursor(&editor->buffer, previous_start + desired_column);
    }

    s64_editor_recalculate_position(editor);
    update_selection_after_move(editor);
    s64_editor_ensure_cursor_visible(editor);
}
#ifdef __CC65__
#pragma register-vars (pop)
#endif

void s64_editor_up(S64Editor* editor)
{
    editor_up(editor, 0u);
}

void s64_editor_down(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int current_start;
    unsigned int current_end;
    unsigned int next_start;
    unsigned int next_end;
    unsigned int desired_column;

    s64_history_break_coalesce(&editor->history);

    if (editor->word_wrap) {
        unsigned int current_row = wrapped_navigation_row(editor, cursor);
        unsigned int next_row;
        unsigned int next_end;

        if (!next_wrapped_row_start(&editor->buffer, current_row, &next_row)) {
            return;
        }

        desired_column = preferred_column(editor, cursor, current_row);
        next_end = wrapped_cursor_end(&editor->buffer, next_row);
        move_wrapped_vertical(editor, next_row, next_end, desired_column, 1u);
        return;
    }

    current_start = s64_editor_internal_line_start(&editor->buffer, cursor);
    current_end = line_end(&editor->buffer, cursor);
    if (current_end >= s64_buffer_length(&editor->buffer)) {
        return;
    }

    desired_column = preferred_column(editor, cursor, current_start);
    next_start = current_end + 1u;
    next_end = line_end(&editor->buffer, next_start);

    if (next_start + desired_column > next_end) {
        s64_buffer_move_cursor(&editor->buffer, next_end);
    } else {
        s64_buffer_move_cursor(&editor->buffer, next_start + desired_column);
    }

    s64_editor_recalculate_position(editor);
    update_selection_after_move(editor);
    s64_editor_ensure_cursor_visible(editor);
}

void s64_editor_home(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    s64_history_break_coalesce(&editor->history);
    s64_buffer_move_cursor(&editor->buffer, editor->position_cursor == cursor
        ? cursor - (editor->column - 1u)
        : s64_editor_internal_line_start(&editor->buffer, cursor));
    s64_editor_recalculate_position(editor);
    s64_editor_internal_reset_preferred_column(editor);
    update_selection_after_move(editor);
    s64_editor_ensure_cursor_visible(editor);
}

static void move_cursor_to_boundary(S64Editor* editor, unsigned int position)
{
    s64_buffer_move_cursor(&editor->buffer, position);
    s64_editor_recalculate_position(editor);
    s64_editor_internal_reset_preferred_column(editor);
    update_selection_after_move(editor);
    refresh_navigation_view(editor);
}

void s64_editor_end(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    s64_history_break_coalesce(&editor->history);
    move_cursor_to_boundary(editor, line_end(&editor->buffer, cursor));
}

#if defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (push, "CODE")
#endif
/* The step target remains in the active MODEL overlay throughout the loop. */
static void move_page(S64Editor* editor, void (*step)(S64Editor*))
{
    unsigned char i;

    for (i = 0u; i < VIEW_ROWS - 1u; ++i) {
        unsigned int before = s64_buffer_cursor(&editor->buffer);
        step(editor);
        if (s64_buffer_cursor(&editor->buffer) == before) {
            break;
        }
    }
}
#if defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (pop)
#endif

void s64_editor_page_up(S64Editor* editor)
{
    editor_up(editor, 1u);
}

void s64_editor_page_down(S64Editor* editor)
{
    move_page(editor, s64_editor_down);
}

#ifdef S64_REU_BUFFER
enum {
    WORD_FORWARD_SEPARATOR = 0u,
    WORD_FORWARD_WORD = 1u,
    WORD_BACKWARD_SEPARATOR = 2u,
    WORD_BACKWARD_WORD = 3u
};
#ifdef __CC65__
#pragma register-vars (push, on)
#endif
static unsigned int word_run_end(
    const S64Buffer* buffer, unsigned int position, unsigned char mode
)
{
    unsigned char reverse = mode >> 1;
    unsigned int start;
    register unsigned char count, index;
#ifndef S64_NATIVE_WORD_SCAN
    unsigned char word = mode & 1u;
    register unsigned char value;
#endif

    for (;;) {
        start = position;
#ifdef S64_NATIVE_WORD_SCAN
        /* The native forward letter scan uses the spare byte as its terminator. */
        count = sizeof(editor_scan) - 1u;
#else
        count = sizeof(editor_scan);
#endif
        if (reverse) {
            if (position < count) count = (unsigned char)position;
            start -= count;
        }
        count = (unsigned char)s64_buffer_read(buffer, start, editor_scan, count);
        if (!count) return position;
#ifdef S64_NATIVE_WORD_SCAN
        index = s64_editor_word_scan(((unsigned int)mode << 8) | count);
        position = start + index;
        /* A complete scan returns the far edge in the requested direction. */
        if (index != (reverse ? 0u : count)) return position;
#else
        if (reverse) {
            index = count;
            while (index) {
                value = editor_scan[index - 1u];
                if (is_word_char(value) != word) return start + index;
                --index;
            }
            position = start;
        } else {
            for (index = 0u; index < count; ++index) {
                value = editor_scan[index];
                if (is_word_char(value) != word) return start + index;
            }
            position = start + count;
        }
#endif
    }
}
#ifdef __CC65__
#pragma register-vars (pop)
#endif
#endif

static unsigned int previous_word_start(const S64Editor* editor, unsigned int position)
{
#ifdef S64_REU_BUFFER
    position = word_run_end(&editor->buffer, position, WORD_BACKWARD_SEPARATOR);
    return word_run_end(&editor->buffer, position, WORD_BACKWARD_WORD);
#else
    while (position > 0u && !is_word_char(s64_buffer_char_at(&editor->buffer, position - 1u))) {
        --position;
    }
    while (position > 0u && is_word_char(s64_buffer_char_at(&editor->buffer, position - 1u))) {
        --position;
    }

    return position;
#endif
}

void s64_editor_word_left(S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int position = cursor;

    s64_history_break_coalesce(&editor->history);

    position = previous_word_start(editor, position);
    if (s64_buffer_read_error(&editor->buffer)) return;

    move_cursor_to_boundary(editor, position);
}

#ifdef __CC65__
#pragma register-vars (push, on)
#endif
void s64_editor_word_right(register S64Editor* editor)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
#ifdef S64_REU_BUFFER
    unsigned int position;
    register unsigned int word_end;
    register unsigned int run;
#else
    unsigned int position = cursor;
    unsigned int length = s64_buffer_length(&editor->buffer);
#endif

    s64_history_break_coalesce(&editor->history);

#ifdef S64_REU_BUFFER
    word_end = word_run_end(&editor->buffer, cursor, WORD_FORWARD_WORD);
    position = word_run_end(&editor->buffer, word_end, WORD_FORWARD_SEPARATOR);
    if (s64_buffer_read_error(&editor->buffer)) return;

    if (editor->position_cursor == cursor) {
        run = word_end - cursor;
        /* The scanned word has no spaces or newlines. Its rows keep the
         * current alignment. Leave a full screen for its tail and the
         * following separator. Only the separator can change the line. */
        if (run >= VIEW_ROWS * VIEW_COLUMNS && editor->word_wrap) {
            editor->view_start = word_end - VIEW_ROWS * VIEW_COLUMNS
                - (run + editor->view_cursor_column) % VIEW_COLUMNS;
        }
        editor->position_cursor = word_end;
        editor->column += run;
    }
#else
    while (position < length && is_word_char(s64_buffer_char_at(&editor->buffer, position))) {
        ++position;
    }
    while (position < length && !is_word_char(s64_buffer_char_at(&editor->buffer, position))) {
        ++position;
    }
#endif

    move_cursor_to_boundary(editor, position);
}
#ifdef __CC65__
#pragma register-vars (pop)
#endif

#ifndef S64_REU_BUFFER
int s64_editor_go_to_line(S64Editor* editor, unsigned int line_number)
{
    unsigned int i;
    unsigned int current_line = 1u;
    unsigned int length = s64_buffer_length(&editor->buffer);

    s64_history_break_coalesce(&editor->history);

    if (line_number == 0u) {
        return 0;
    }

    if (line_number == 1u) {
        s64_buffer_move_cursor(&editor->buffer, 0u);
    } else {
        for (i = 0u; i < length; ++i) {
            if (s64_buffer_char_at(&editor->buffer, i) == '\n') {
                ++current_line;
                if (current_line == line_number) {
                    s64_buffer_move_cursor(&editor->buffer, i + 1u);
                    break;
                }
            }
        }

        if (current_line != line_number) {
            return 0;
        }
    }

    editor->line = line_number;
    editor->column = 1u;
    editor->position_cursor = s64_buffer_cursor(&editor->buffer);
    s64_editor_internal_reset_preferred_column(editor);
    update_selection_after_move(editor);
    s64_editor_ensure_cursor_visible(editor);
    return 1;
}

#else
int s64_editor_go_to_line(S64Editor* editor, unsigned int line_number)
{
    unsigned int position = 0u;
    unsigned int current_line = 1u;
    unsigned int length = s64_buffer_length(&editor->buffer);
    unsigned int count;
    const unsigned char* next;
    const unsigned char* end;

    s64_history_break_coalesce(&editor->history);

    if (line_number == 0u) {
        return 0;
    }

    if (line_number != 1u && editor->position_cursor == s64_buffer_cursor(&editor->buffer)) {
        current_line = editor->line;
        position = editor->position_cursor - (editor->column - 1u);
    }

    if (current_line > line_number && position != 0u) {
        --position; /* Skip the newline that ends the preceding line. */
        while (position != 0u && current_line > line_number) {
            count = position > sizeof(editor_scan) ? sizeof(editor_scan) : position;
            position -= count;
            if (s64_buffer_read(&editor->buffer, position, editor_scan, count) != count)
                return 0;
            next = editor_scan + count;
            while (next != editor_scan) {
                if (*--next == '\n' && --current_line == line_number) {
                    position += (unsigned int)(next - editor_scan) + 1u;
                    break;
                }
            }
        }
    }

    /* One block can contain several target line boundaries. */
    while (current_line < line_number && position < length) {
        count = length - position;
        if (count > sizeof(editor_scan)) count = sizeof(editor_scan);
        if (s64_buffer_read(&editor->buffer, position, editor_scan, count) != count) {
            return 0;
        }
        end = editor_scan + count;
        next = editor_scan;
        while (current_line < line_number && (next = memchr(next, '\n', end - next)) != 0) {
            ++next;
            ++current_line;
        }
        position += next == 0 ? count : (unsigned int)(next - editor_scan);
    }

    if (current_line != line_number || s64_buffer_read_error(&editor->buffer)
        || !s64_buffer_move_cursor(&editor->buffer, position)) {
        return 0;
    }

    editor->line = line_number;
    editor->column = 1u;
    editor->position_cursor = position;
    s64_editor_internal_reset_preferred_column(editor);
    update_selection_after_move(editor);
    s64_editor_ensure_cursor_visible(editor);
    return 1;
}

#endif

int s64_editor_find_next(S64Editor* editor, const char* query, unsigned char wrap)
{
    unsigned int query_length;
    unsigned int start;
    unsigned int found;

    if (!text_length(query, &query_length) || query_length == 0u) {
        return 0;
    }

    start = s64_editor_has_selection(editor)
        ? s64_editor_selection_end(editor)
        : s64_buffer_cursor(&editor->buffer);

    if (!find_forward_position(&editor->buffer, query, query_length, start, &found)) {
        if (s64_buffer_read_error(&editor->buffer) || !wrap || start == 0u
            || !find_forward_position(&editor->buffer, query, query_length, 0u, &found)) {
            return 0;
        }
    }

    if (s64_buffer_read_error(&editor->buffer)) return 0;
    select_range(editor, found, query_length);
    return 1;
}

int s64_editor_find_previous(S64Editor* editor, const char* query, unsigned char wrap)
{
    unsigned int query_length;
    unsigned int before;
    unsigned int found;
    unsigned int length = s64_buffer_length(&editor->buffer);

    if (!text_length(query, &query_length) || query_length == 0u) {
        return 0;
    }

    before = s64_editor_has_selection(editor)
        ? s64_editor_selection_start(editor)
        : s64_buffer_cursor(&editor->buffer);

    if (!find_backward_position(&editor->buffer, query, query_length, before, &found)) {
        if (s64_buffer_read_error(&editor->buffer) || !wrap || before == length
            || !find_backward_position(&editor->buffer, query, query_length, length, &found)) {
            return 0;
        }
    }

    if (s64_buffer_read_error(&editor->buffer)) return 0;
    select_range(editor, found, query_length);
    return 1;
}

int s64_editor_replace_selection(S64Editor* editor, const char* replacement)
{
    unsigned int i;
    unsigned int replacement_length;
    unsigned int start;
    unsigned int end;
    unsigned int selected;
    unsigned char captured;

    if (!text_length(replacement, &replacement_length) || !s64_editor_has_selection(editor)) {
        return 0;
    }

    start = s64_editor_selection_start(editor);
    end = s64_editor_selection_end(editor);
    selected = end - start;
    if (replacement_length > (unsigned int)(s64_buffer_free(&editor->buffer) + selected)) {
        return 0;
    }

    captured = s64_editor_internal_history_begin(editor, start, end);

    if (!delete_selection(editor)) {
        if (captured) {
            s64_history_reset(&editor->history);
        }
        return 0;
    }

    for (i = 0u; i < replacement_length; ++i) {
        if (!s64_buffer_insert(&editor->buffer, (unsigned char)replacement[i])) {
            if (captured) {
                s64_history_reset(&editor->history);
            }
            /* delete_selection already proved the prefix before `start`;
             * a partial replacement only rebuilds position state from it. */
            finish_content_edit(editor);
            return 0;
        }
    }

    finish_content_edit(editor);
    s64_editor_internal_history_commit(editor, replacement_length, 0u, captured);
    return 1;
}

void s64_editor_internal_finish_replacements(
    S64Editor* editor, unsigned char captured, unsigned char complete
)
{
    if (!complete) s64_history_reset(&editor->history);
    editor->position_cursor = POSITION_INVALID;
    finish_content_edit(editor);
    if (complete) {
        s64_editor_internal_history_commit(
            editor, s64_buffer_length(&editor->buffer), 0u, captured
        );
    }
}

S64ReplaceResult s64_editor_replace_all(
    S64Editor* editor,
    const char* query,
    const char* replacement,
    unsigned int* replacements
)
{
#if defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
    return s64_editor_replace_all_batched(editor, query, replacement, replacements);
#else
    unsigned int query_length;
    unsigned int replacement_length;
    unsigned int count = 0u;
    unsigned int position = 0u;
    unsigned int found;
    unsigned int length = s64_buffer_length(&editor->buffer);
    unsigned int remaining;
    unsigned long final_length;
    unsigned char captured;

    if (replacements != 0) {
        *replacements = 0u;
    }

    if (!text_length(query, &query_length) || query_length == 0u
        || !text_length(replacement, &replacement_length)) {
        return S64_REPLACE_REFUSED;
    }
    if (s64_buffer_read_error(&editor->buffer)) return S64_REPLACE_INTERRUPTED;
    if (strcmp(query, replacement) == 0) return S64_REPLACE_UNCHANGED;

    while (find_forward_position(&editor->buffer, query, query_length, position, &found)) {
        ++count;
        position = found + query_length;
    }
    if (s64_buffer_read_error(&editor->buffer)) return S64_REPLACE_INTERRUPTED;

    final_length = (unsigned long)length;
    if (replacement_length >= query_length) {
        final_length += (unsigned long)count
            * (unsigned long)(replacement_length - query_length);
    } else {
        final_length -= (unsigned long)count
            * (unsigned long)(query_length - replacement_length);
    }

    if (final_length > (unsigned long)S64_BUFFER_CAPACITY) {
        return S64_REPLACE_REFUSED;
    }

    if (count == 0u) {
        return S64_REPLACE_OK;
    }

    captured = s64_editor_internal_history_begin(editor, 0u, length);
    position = 0u;
    remaining = count;
    /* Intermediate matches never reach the UI. Rebuild position and wrapping
     * once, after the last replacement or after a failure. */
    for (; remaining != 0u; --remaining) {
        if (!find_forward_position(&editor->buffer, query, query_length, position, &found)
            || !s64_buffer_delete_range(&editor->buffer, found, found + query_length)
            || !s64_buffer_insert_bytes(&editor->buffer, (const unsigned char*)replacement,
                replacement_length)) {
            goto failed;
        }
        position = s64_buffer_cursor(&editor->buffer);
    }

    s64_editor_internal_finish_replacements(editor, captured, 1u);

    if (replacements != 0) {
        *replacements = count;
    }
    return S64_REPLACE_OK;

failed:
    if (replacements != 0) *replacements = count - remaining;
    s64_editor_internal_finish_replacements(editor, captured, 0u);
    return S64_REPLACE_INTERRUPTED;
#endif
}

int s64_editor_point(
    S64Editor* editor,
    unsigned char view_row,
    unsigned char view_column,
    unsigned char extend_selection
)
{
    unsigned int position;
    unsigned int end;
    unsigned int row_start = 0u;
    unsigned int length = s64_buffer_length(&editor->buffer);
    unsigned char row;

    if (view_row >= VIEW_ROWS || view_column >= VIEW_COLUMNS) {
        return 0;
    }

    if (editor->word_wrap) {
        position = editor->view_start;
        for (row = 0u; row < view_row; ++row) {
            unsigned int next;
            if (!next_wrapped_row_start(&editor->buffer, position, &next)) {
                break;
            }
            position = next;
        }
        row_start = position;
        end = wrapped_cursor_end(&editor->buffer, position);
        if (position + view_column < end) {
            position += view_column;
        } else {
            position = end;
        }
    } else {
        position = editor->view_start;
        for (row = 0u; row < view_row; ++row) {
            end = line_end(&editor->buffer, position);
            if (end >= length) {
                break;
            }
            position = end + 1u;
        }
        end = line_end(&editor->buffer, position);
        if ((unsigned int)editor->view_column + view_column < end - position) {
            position += (unsigned int)editor->view_column + view_column;
        } else {
            position = end;
        }
    }

    s64_history_break_coalesce(&editor->history);
    if (!extend_selection) {
        editor->selection_anchor = position;
        editor->selection_valid = 0u;
        editor->mark_mode = 0u;
    }
    if (!s64_buffer_move_cursor(&editor->buffer, position)) {
        return 0;
    }
    if (extend_selection) {
        editor->selection_valid = editor->selection_anchor != position;
        editor->mark_mode = 0u;
    }
    s64_editor_internal_reset_preferred_column(editor);
    s64_editor_recalculate_position(editor);
    if (editor->word_wrap) {
        /* The pointer was already mapped through the displayed rows. */
        editor->view_cursor_row = row;
        editor->view_cursor_column = (unsigned char)(position - row_start);
    } else {
        s64_editor_ensure_cursor_visible(editor);
    }
    return 1;
}

void s64_editor_toggle_insert(S64Editor* editor)
{
    s64_history_break_coalesce(&editor->history);
    editor->insert_mode = editor->insert_mode ? 0u : 1u;
}

void s64_editor_toggle_word_wrap(S64Editor* editor)
{
    editor->word_wrap = editor->word_wrap ? 0u : 1u;
    if (!editor->word_wrap) {
        editor->view_start = s64_editor_internal_line_start(&editor->buffer, editor->view_start);
    }
    editor->view_column = 0u;
    s64_editor_ensure_cursor_visible(editor);
}

void s64_editor_toggle_mark(S64Editor* editor)
{
    s64_history_break_coalesce(&editor->history);
    if (editor->mark_mode) {
        editor->mark_mode = 0u;
        editor->selection_valid = editor->selection_anchor
            != s64_buffer_cursor(&editor->buffer);
        return;
    }

    editor->selection_anchor = s64_buffer_cursor(&editor->buffer);
    editor->selection_valid = 0u;
    editor->mark_mode = 1u;
}

void s64_editor_select_all(S64Editor* editor)
{
    select_range(editor, 0u, s64_buffer_length(&editor->buffer));
}

int s64_editor_copy(const S64Editor* editor, S64Clipboard* clipboard)
{
    unsigned int i;
    unsigned int start;
    unsigned int end;
    unsigned int length;

    if (!s64_editor_has_selection(editor)) {
        return 0;
    }

    start = s64_editor_selection_start(editor);
    end = s64_editor_selection_end(editor);
    length = end - start;

    if (length > S64_CLIPBOARD_CAPACITY) {
        return 0;
    }

#ifdef S64_REU_BUFFER
    clipboard->length = 0u;
    i = 0u;
    while (i < length) {
        unsigned int count = length - i;

        if (count > S64_CLIPBOARD_TRANSFER_SIZE) {
            count = S64_CLIPBOARD_TRANSFER_SIZE;
        }
        if (s64_buffer_read(
                &editor->buffer,
                start + i,
                editor_scan,
                count
            ) != count
            || !s64_clipboard_write(
                clipboard,
                i,
                editor_scan,
                count
            )) {
            clipboard->length = 0u;
            return 0;
        }
        i += count;
    }
#else
    for (i = 0u; i < length; ++i) {
        clipboard->data[i] = s64_buffer_char_at(&editor->buffer, start + i);
    }
#endif
    clipboard->length = length;
    return 1;
}

int s64_editor_cut(S64Editor* editor, S64Clipboard* clipboard)
{
    unsigned int start;
    unsigned int end;
    unsigned char captured;

    if (!s64_editor_copy(editor, clipboard)) {
        return 0;
    }

    start = s64_editor_selection_start(editor);
    end = s64_editor_selection_end(editor);
    captured = s64_editor_internal_history_begin(editor, start, end);

    if (!delete_selection(editor)) {
        if (captured) {
            s64_history_reset(&editor->history);
        }
        return 0;
    }

    s64_editor_internal_history_commit(editor, 0u, 0u, captured);
    return 1;
}

int s64_editor_paste(S64Editor* editor, const S64Clipboard* clipboard)
{
    unsigned int i;
    unsigned int selected = 0u;
    unsigned int start = s64_buffer_cursor(&editor->buffer);
    unsigned int end = start;
    unsigned char captured;

    editor->local_edit = 0u;
    if (clipboard->length == 0u) {
        return 0;
    }

    if (s64_editor_has_selection(editor)) {
        start = s64_editor_selection_start(editor);
        end = s64_editor_selection_end(editor);
        selected = end - start;
    }

    if (clipboard->length > (unsigned int)(s64_buffer_free(&editor->buffer) + selected)) {
        return 0;
    }

    captured = s64_editor_internal_history_begin(editor, start, end);
    if (selected != 0u && !s64_buffer_delete_range(&editor->buffer, start, end)) {
        if (captured) {
            s64_history_reset(&editor->history);
        }
        return 0;
    }

#ifdef S64_REU_BUFFER
#ifdef S64_INDEPENDENT_EDITOR
    if (!s64_buffer_prepare_insert(&editor->buffer)) goto paste_failed;
#endif
    i = 0u;
    while (i < clipboard->length) {
        unsigned int count = clipboard->length - i;

        if (count > S64_CLIPBOARD_TRANSFER_SIZE) {
            count = S64_CLIPBOARD_TRANSFER_SIZE;
        }
        if (s64_clipboard_read(
                clipboard,
                i,
                editor_scan,
                count
            ) != count) {
            goto paste_failed;
        }

        if (!s64_buffer_insert_bytes(&editor->buffer, editor_scan, count))
            goto paste_failed;
        i += count;
    }
#else
    for (i = 0u; i < clipboard->length; ++i) {
        if (!s64_buffer_insert(&editor->buffer, clipboard->data[i])) {
            goto paste_failed;
        }
    }
#endif

    if (selected != 0u) editor->position_cursor = POSITION_INVALID;
    finish_edit(editor, selected == 0u);
    s64_editor_internal_history_commit(editor, clipboard->length, 0u, captured);
    return 1;

paste_failed:
    /* Keep partial text recoverable, but never reuse an incomplete transaction. */
    s64_history_reset(&editor->history);
    if (selected != 0u || s64_buffer_cursor(&editor->buffer) != start) {
        editor->position_cursor = POSITION_INVALID;
        finish_content_edit(editor);
    }
    return 0;
}
