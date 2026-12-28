#include "editor.h"
#include "editor_internal.h"

#include <stdint.h>
#include <string.h>
#include "charset.h"

static uint8_t bytes_match(const S64Buffer* buffer, unsigned int position,
    const char* text, unsigned int length);

#if defined(S64_REU_BUFFER) && (!defined(__CC65__) || defined(S64_INDEPENDENT_EDITOR))
/* On interruption leave the cursor at the first uncommitted match. */
static int stage_replacement(S64Buffer* buffer, unsigned int position,
    unsigned int consumed, const unsigned char* data, unsigned int produced)
{
    if (s64_buffer_replace_bytes(buffer, position, position + consumed, data, produced)) return 1;
    s64_buffer_move_cursor(buffer, position);
    return 0;
}

/* A null replacement counts matches. Otherwise, remaining starts at the
 * preflight count and decreases only after a whole batch has been installed. */
static int scan_replacements(
    S64Buffer* buffer, const char* query, unsigned int query_length,
    const char* replacement, unsigned int replacement_length,
    unsigned int* remaining
)
{
    unsigned char source[128], output[64];
    unsigned char available, starts, consumed, produced, matches;
    const unsigned char* next;
    unsigned char batch;
    unsigned int position = 0u;

    while (!replacement || *remaining) {
        if (query_length > sizeof(source)) {
            if (query_length > s64_buffer_length(buffer) - position) break;
            if (!bytes_match(buffer, position, query, query_length)) {
                if (s64_buffer_read_error(buffer)) return 0;
                ++position;
                continue;
            }
            if (s64_buffer_read_error(buffer)) return 0;
            goto matched_one;
        }
        batch = replacement && *remaining >= 8u && replacement_length <= sizeof(output)
            && s64_buffer_free(buffer) >= sizeof(output);
        available = (unsigned char)s64_buffer_read(buffer, position, source, sizeof(source));
        if (available < query_length) return !replacement && !s64_buffer_read_error(buffer);
        starts = (unsigned char)(available - query_length + 1u);
        consumed = produced = matches = 0u;
        if (batch && source[0] != (unsigned char)query[0]) {
            /* Skip the unmatched prefix without staging it. Search only legal
             * starts so a query crossing the read boundary is reconsidered. */
            next = memchr(source, (unsigned char)query[0], starts);
            position += next ? (unsigned int)(next - source) : starts;
            continue;
        }
        while (consumed < starts) {
            if (!batch) {
                next = memchr(source + consumed, (unsigned char)query[0], starts - consumed);
                if (!next) {
                    consumed = starts;
                    break;
                }
                consumed = (unsigned char)(next - source);
            }
            if (source[consumed] == (unsigned char)query[0]
                && memcmp(source + consumed, query, query_length) == 0) {
                if (replacement) {
                    if (!batch) {
                        position += consumed;
                        goto matched_one;
                    }
                    if (produced + replacement_length > sizeof(output)) break;
                    memcpy(output + produced, replacement, replacement_length);
                    produced += replacement_length;
                }
                consumed += query_length;
                ++matches;
                if (replacement && matches == *remaining) break;
            } else {
                if (batch) {
                    if (produced == sizeof(output)) break;
                    /* After a lone leading match, leave an unchanged tail
                     * in place. Check once, without slowing dense matches. */
                    if (matches && consumed == query_length
                        && !memchr(source + consumed, (unsigned char)query[0], starts - consumed)) break;
                    output[produced++] = source[consumed];
                }
                ++consumed;
            }
        }
        if (!replacement) {
            *remaining += matches;
        } else if (matches) {
            if (!stage_replacement(buffer, position, consumed, output, produced)) return 0;
            position += produced;
            *remaining -= matches;
            continue;
        }
        position += consumed;
        continue;

matched_one:
        if (!replacement) {
            position += query_length;
            ++*remaining;
            continue;
        }
        if (!stage_replacement(buffer, position, query_length,
            (const unsigned char*)replacement, replacement_length)) return 0;
        position += replacement_length;
        --*remaining;
    }
    return !replacement || *remaining == 0u;
}

S64ReplaceResult s64_editor_replace_all_batched(
    S64Editor* editor, const char* query, const char* replacement,
    unsigned int* replacements
)
{
    unsigned int query_length, replacement_length, remaining, length;
    unsigned int count = 0u;
    unsigned char captured, complete;
    unsigned long final_length;

    if (replacements) *replacements = 0u;
    if (!query || !replacement) return S64_REPLACE_REFUSED;
    query_length = strlen(query);
    replacement_length = strlen(replacement);
    if (!query_length || query_length > S64_BUFFER_CAPACITY
        || replacement_length > S64_BUFFER_CAPACITY) return S64_REPLACE_REFUSED;
    if (s64_buffer_read_error(&editor->buffer)) return S64_REPLACE_INTERRUPTED;
    if (strcmp(query, replacement) == 0) return S64_REPLACE_UNCHANGED;
    if (!scan_replacements(&editor->buffer, query, query_length, 0, 0u, &count))
        return S64_REPLACE_INTERRUPTED;
    if (!count) return S64_REPLACE_OK;

    length = s64_buffer_length(&editor->buffer);
    final_length = length - (unsigned long)count * query_length
        + (unsigned long)count * replacement_length;
    if (final_length > S64_BUFFER_CAPACITY) return S64_REPLACE_REFUSED;

    captured = s64_editor_internal_history_begin(editor, 0u, length);
    remaining = count;
    complete = (unsigned char)scan_replacements(&editor->buffer, query, query_length,
        replacement, replacement_length, &remaining);
    s64_editor_internal_finish_replacements(editor, captured, complete);
    if (replacements) *replacements = count - remaining;
    return complete ? S64_REPLACE_OK : S64_REPLACE_INTERRUPTED;
}
#endif

static uint8_t bytes_match(
    const S64Buffer* buffer,
    unsigned int position,
    const char* text,
    unsigned int length
)
{
    unsigned int i;
    unsigned int buffer_length = s64_buffer_length(buffer);

    if (position > buffer_length || length > buffer_length - position) {
        return 0u;
    }

    for (i = 0u; i < length; ++i) {
        if (s64_buffer_char_at(buffer, position + i) != (unsigned char)text[i]) {
            return 0u;
        }
    }

    return 1u;
}


static int insert_text_at(
    S64Buffer* buffer,
    unsigned int position,
    const char* text,
    unsigned int length
)
{
    unsigned int i;

    if (!s64_buffer_move_cursor(buffer, position)) {
        return 0;
    }

    for (i = 0u; i < length; ++i) {
        if (!s64_buffer_insert(buffer, (unsigned char)text[i])) {
            return 0;
        }
    }

    return 1;
}


static void finish_format_edit(
    S64Editor* editor,
    unsigned int selection_start,
    unsigned int selection_end,
    uint8_t preserve_selection
)
{
    S64HistoryState state;
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);

    state.cursor = preserve_selection ? selection_end : cursor;
    state.selection_anchor = preserve_selection ? selection_start : cursor;
    state.selection_valid = preserve_selection
        && selection_end > selection_start;
    state.mark_mode = 0u;

    s64_editor_internal_restore_history_state(editor, &state);
    editor->dirty = 1u;
}


/* A failed format can leave changed text with stale undo and selection offsets. */
static void finish_failed_format(S64Editor* editor)
{
    s64_history_reset(&editor->history);
    finish_format_edit(editor, 0u, 0u, 0u);
}


static int format_wrapper(
    S64Editor* editor,
    const char* marker,
    unsigned int marker_length,
    uint8_t italic_marker
)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int start;
    unsigned int end;
    unsigned int left_stars = 0u;
    unsigned int right_stars = 0u;
    uint8_t remove_existing = 0u;
    unsigned char captured;

    if (!s64_editor_has_selection(editor)) {
        if (s64_buffer_free(&editor->buffer) < marker_length * 2u) {
            return 0;
        }

        captured = s64_editor_internal_history_begin(editor, cursor, cursor);
        if (!insert_text_at(&editor->buffer, cursor, marker, marker_length)
            || !insert_text_at(
                &editor->buffer,
                cursor + marker_length,
                marker,
                marker_length
            )) {
            finish_failed_format(editor);
            return 0;
        }

        s64_buffer_move_cursor(&editor->buffer, cursor + marker_length);
        finish_format_edit(editor, 0u, 0u, 0u);
        s64_editor_internal_history_commit(editor, marker_length * 2u, 0u, captured);
        return 1;
    }

    start = s64_editor_selection_start(editor);
    end = s64_editor_selection_end(editor);

    if (italic_marker) {
        while (start > left_stars
            && s64_buffer_char_at(&editor->buffer, start - left_stars - 1u) == '*') {
            ++left_stars;
        }
        while (end + right_stars < s64_buffer_length(&editor->buffer)
            && s64_buffer_char_at(&editor->buffer, end + right_stars) == '*') {
            ++right_stars;
        }

        remove_existing = (left_stars & 1u) != 0u
            && (right_stars & 1u) != 0u;
    } else {
        remove_existing = start >= marker_length
            && bytes_match(
                &editor->buffer,
                start - marker_length,
                marker,
                marker_length
            )
            && bytes_match(&editor->buffer, end, marker, marker_length);
    }

    if (remove_existing) {
        unsigned int remove_length = italic_marker ? 1u : marker_length;

        captured = s64_editor_internal_history_begin(
            editor,
            start - remove_length,
            end + remove_length
        );
        if (!s64_buffer_delete_range(
                &editor->buffer,
                end,
                end + remove_length
            )
            || !s64_buffer_delete_range(
                &editor->buffer,
                start - remove_length,
                start
            )) {
            finish_failed_format(editor);
            return 0;
        }

        finish_format_edit(
            editor,
            start - remove_length,
            end - remove_length,
            1u
        );
        s64_editor_internal_history_commit(editor, end - start, 0u, captured);
        return 1;
    }

    if (s64_buffer_free(&editor->buffer) < marker_length * 2u) {
        return 0;
    }

    captured = s64_editor_internal_history_begin(editor, start, end);
    if (!insert_text_at(&editor->buffer, end, marker, marker_length)
        || !insert_text_at(&editor->buffer, start, marker, marker_length)) {
        finish_failed_format(editor);
        return 0;
    }

    finish_format_edit(
        editor,
        start + marker_length,
        end + marker_length,
        1u
    );
    s64_editor_internal_history_commit(editor, (end - start) + marker_length * 2u, 0u, captured);
    return 1;
}


static unsigned int heading_prefix_length(
    const S64Buffer* buffer,
    unsigned int start
)
{
    unsigned int length = s64_buffer_length(buffer);
    unsigned int count = 0u;

    while (start + count < length
        && count < 6u
        && s64_buffer_char_at(buffer, start + count) == '#') {
        ++count;
    }

    if (count != 0u
        && start + count < length
        && s64_buffer_char_at(buffer, start + count) == ' ') {
        return count + 1u;
    }

    return 0u;
}


static int replace_line_prefix(
    S64Editor* editor,
    const char* prefix,
    unsigned int prefix_length,
    unsigned int existing_length
)
{
    unsigned int cursor = s64_buffer_cursor(&editor->buffer);
    unsigned int start = s64_editor_internal_line_start(&editor->buffer, cursor);
    unsigned int new_cursor;
    unsigned int relative = cursor - start;
    unsigned int extra = prefix_length > existing_length
        ? prefix_length - existing_length
        : 0u;
    unsigned char captured;

    if (extra > s64_buffer_free(&editor->buffer)) {
        return 0;
    }

    captured = s64_editor_internal_history_begin(editor, start, start + existing_length);

    if (existing_length != 0u
        && !s64_buffer_delete_range(
            &editor->buffer,
            start,
            start + existing_length
        )) {
        finish_failed_format(editor);
        return 0;
    }

    if (prefix_length != 0u
        && !insert_text_at(&editor->buffer, start, prefix, prefix_length)) {
        finish_failed_format(editor);
        return 0;
    }

    if (relative <= existing_length) {
        new_cursor = start + (relative < prefix_length ? relative : prefix_length);
    } else {
        new_cursor = cursor - existing_length + prefix_length;
    }
    s64_buffer_move_cursor(&editor->buffer, new_cursor);
    finish_format_edit(editor, 0u, 0u, 0u);
    s64_editor_internal_history_commit(editor, prefix_length, 0u, captured);
    return 1;
}


int s64_editor_format_bold(S64Editor* editor)
{
    return format_wrapper(editor, "**", 2u, 0u);
}


int s64_editor_format_italic(S64Editor* editor)
{
    return format_wrapper(editor, "*", 1u, 1u);
}


int s64_editor_format_heading(S64Editor* editor, unsigned char level)
{
    unsigned int cursor;
    unsigned int start;
    unsigned int existing;
    char prefix[8];
    unsigned int i;

    if (editor == 0 || level < 1u || level > 2u) {
        return 0;
    }

    cursor = s64_buffer_cursor(&editor->buffer);
    start = s64_editor_internal_line_start(&editor->buffer, cursor);
    existing = heading_prefix_length(&editor->buffer, start);

    if (existing == (unsigned int)level + 1u) {
        return replace_line_prefix(editor, "", 0u, existing);
    }

    for (i = 0u; i < level; ++i) {
        prefix[i] = '#';
    }
    prefix[level] = ' ';
    prefix[level + 1u] = '\0';

    return replace_line_prefix(
        editor,
        prefix,
        (unsigned int)level + 1u,
        existing
    );
}


int s64_editor_format_list_item(S64Editor* editor)
{
    unsigned int cursor;
    unsigned int start;
    unsigned int existing = 0u;

    if (editor == 0) {
        return 0;
    }

    cursor = s64_buffer_cursor(&editor->buffer);
    start = s64_editor_internal_line_start(&editor->buffer, cursor);

    if (bytes_match(&editor->buffer, start, "- ", 2u)) {
        existing = 2u;
        return replace_line_prefix(editor, "", 0u, existing);
    }

    return replace_line_prefix(editor, "- ", 2u, 0u);
}




/* Links remain portable source text. Only simple, single-line inline links
 * are recognized for in-place URL editing; arbitrary markup stays untouched. */
static int link_text_ok(const char* text, unsigned int limit, unsigned int* length, unsigned char url)
{
    unsigned int i;
    unsigned char ascii;

    if (text == 0 || text[0] == '\0') return 0;
    for (i = 0u; text[i] != '\0'; ++i) {
        if (i >= limit || !s64_charset_native_to_ascii((unsigned char)text[i], &ascii)
            || ascii < 0x20u || ascii == 0x7fu || ascii == '[' || ascii == ']'
            || ascii == 0x5cu || (url && (ascii == ' ' || ascii == '('
            || ascii == ')' || ascii == '<' || ascii == '>' || ascii == '"'))) return 0;
    }
    *length = i;
    return 1;
}

static int http_prefix(const char* url, const char* prefix)
{
    unsigned int i;
    unsigned char ascii, expected;
    for (i = 0u; prefix[i] != '\0'; ++i) {
        if (!url[i] || !s64_charset_native_to_ascii((unsigned char)url[i], &ascii)) return 0;
        if (ascii >= 0x41u && ascii <= 0x5au) ascii = (unsigned char)(ascii + 32u);
        if (!s64_charset_native_to_ascii((unsigned char)prefix[i], &expected)
            || ascii != expected) return 0;
    }
    return url[i] != '\0';
}

static int link_url_ok(const char* url, unsigned int* length)
{
    if (!link_text_ok(url, 254u, length, 1u)) return 0;
    if (url[0] == '/' && url[1] == '/') return 0;
    if (strchr(url, ':') && !http_prefix(url, "http://") && !http_prefix(url, "https://")) return 0;
    return 1;
}

static int link_url_span(const S64Editor* editor, unsigned int* start, unsigned int* end)
{
    const S64Buffer* b = &editor->buffer;
    unsigned int cursor = s64_buffer_cursor(b);
    unsigned int length = s64_buffer_length(b);
    unsigned int first = cursor > 340u ? cursor - 340u : 0u;
    unsigned int i, j, k, count;
    unsigned char ascii;

    for (i = first; i <= cursor && i < length; ++i) {
        if (s64_buffer_char_at(b, i) != '['
            || (i != 0u && s64_buffer_char_at(b, i - 1u) == '\\')) continue;
        j = i + 1u;
        for (count = 0u; j < length && count <= 80u; ++j, ++count) {
            if (s64_buffer_char_at(b, j) == ']') break;
            if (!s64_charset_native_to_ascii(s64_buffer_char_at(b, j), &ascii)
                || ascii < 0x20u || ascii == '[' || ascii == 0x5cu) break;
        }
        if (count == 0u || count > 80u || j + 2u >= length
            || s64_buffer_char_at(b, j) != ']'
            || s64_buffer_char_at(b, j + 1u) != '(') continue;
        k = j + 2u;
        for (count = 0u; k < length && count <= 254u; ++k, ++count) {
            if (s64_buffer_char_at(b, k) == ')') break;
            if (!s64_charset_native_to_ascii(s64_buffer_char_at(b, k), &ascii)
                || ascii <= 0x20u || ascii == '[' || ascii == ']'
                || ascii == '(' || ascii == 0x5cu) break;
        }
        if (count == 0u || count > 254u || k >= length
            || s64_buffer_char_at(b, k) != ')' || cursor > k) continue;
        *start = j + 2u;
        *end = k;
        return 1;
    }
    return 0;
}

int s64_editor_link_at_cursor(const S64Editor* editor)
{
    unsigned int start, end;
    return editor != 0 && link_url_span(editor, &start, &end);
}

int s64_editor_format_link(S64Editor* editor, const char* label, const char* url)
{
    unsigned int start, end, url_length, label_length = 0u;
    unsigned int extra, i;
    unsigned char captured;
    unsigned char ascii;
    S64Buffer* b;

    if (editor == 0 || !link_url_ok(url, &url_length)) return 0;
    b = &editor->buffer;

    if (s64_editor_has_selection(editor)) {
        start = s64_editor_selection_start(editor);
        end = s64_editor_selection_end(editor);
        if (end - start > 80u) return 0;
        for (i = start; i < end; ++i) {
            if (!s64_charset_native_to_ascii(s64_buffer_char_at(b, i), &ascii)
                || ascii < 0x20u || ascii == '[' || ascii == ']' || ascii == 0x5cu) return 0;
        }
        extra = url_length + 4u;
        if (s64_buffer_free(b) < extra) return 0;
        captured = s64_editor_internal_history_begin(editor, start, end);
        if (!insert_text_at(b, end, "](", 2u)
            || !insert_text_at(b, end + 2u, url, url_length)
            || !insert_text_at(b, end + url_length + 2u, ")", 1u)
            || !insert_text_at(b, start, "[", 1u)) goto failed;
        s64_buffer_move_cursor(b, end + extra);
        finish_format_edit(editor, 0u, 0u, 0u);
        s64_editor_internal_history_commit(editor, end - start + extra, 0u, captured);
        return 1;
    }

    if (link_url_span(editor, &start, &end)) {
        extra = end - start;
        if (url_length > extra && s64_buffer_free(b) < url_length - extra) return 0;
        captured = s64_editor_internal_history_begin(editor, start, end);
        if (!s64_buffer_delete_range(b, start, end)
            || !insert_text_at(b, start, url, url_length)) goto failed;
        s64_buffer_move_cursor(b, start + url_length);
        finish_format_edit(editor, 0u, 0u, 0u);
        s64_editor_internal_history_commit(editor, url_length, 0u, captured);
        return 1;
    }

    if (!link_text_ok(label, 80u, &label_length, 0u)) return 0;
    start = s64_buffer_cursor(b);
    extra = label_length + url_length + 4u;
    if (s64_buffer_free(b) < extra) return 0;
    captured = s64_editor_internal_history_begin(editor, start, start);
    if (!insert_text_at(b, start, "[", 1u)
        || !insert_text_at(b, start + 1u, label, label_length)
        || !insert_text_at(b, start + label_length + 1u, "](", 2u)
        || !insert_text_at(b, start + label_length + 3u, url, url_length)
        || !insert_text_at(b, start + label_length + url_length + 3u, ")", 1u)) goto failed;
    s64_buffer_move_cursor(b, start + extra);
    finish_format_edit(editor, 0u, 0u, 0u);
    s64_editor_internal_history_commit(editor, extra, 0u, captured);
    return 1;

failed:
    finish_failed_format(editor);
    return 0;
}
