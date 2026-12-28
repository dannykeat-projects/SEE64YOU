#include "buffer.h"
#include "platform/reu.h"
#include "platform/reu_layout.h"

#include <string.h>

#ifndef S64_REU_BUFFER
#error "buffer_reu.c requires S64_REU_BUFFER"
#endif

#define S64_REU_WINDOW_SIZE 64u

/* The shipping Publisher appends and reads source without moving the gap.
 * Other Publisher builds and host fixtures may still use editing primitives. */
#if defined(S64_INDEPENDENT_PUBLISHER) && defined(S64_STORAGE_READ_ONLY)
#define S64_REU_PUBLISHER_READ_ONLY 1
#endif

static unsigned char reu_window[S64_REU_WINDOW_SIZE];
#ifndef S64_REU_PUBLISHER_READ_ONLY
static unsigned char reu_insert_value;
#endif
static const S64Buffer* reu_window_owner;
static unsigned int reu_window_start;
static unsigned char reu_window_length;
/* The runtime has one REU document and one shared read window. */
unsigned char s64_buffer_read_failed;

#ifdef S64_INDEPENDENT_EDITOR
unsigned char s64_buffer_document_bank = S64_REU_DOCUMENT_BANK;
#define document_bank s64_buffer_document_bank

void s64_buffer_use_bank(unsigned char bank)
{
    s64_buffer_document_bank = bank;
    reu_window_owner = 0;
    s64_buffer_read_failed = 0u;
}
#else
#define document_bank S64_REU_DOCUMENT_BANK
#endif

/* Publisher loads with append; it has no callers of the editing primitives.
 * Keep its existing read-only build's scarce resident space for serialization. */
#ifdef S64_STORAGE_READ_ONLY
#define edit_read_error(buffer) 0u
#else
#define edit_read_error(buffer) s64_buffer_read_error(buffer)
#endif

static void invalidate_window(const S64Buffer* buffer)
{
    if (reu_window_owner == buffer) {
        reu_window_owner = 0;
        reu_window_length = 0u;
    }
}

static unsigned int physical_position(
    const S64Buffer* buffer,
    unsigned int logical
)
{
    if (logical < buffer->gap_start) {
        return logical;
    }

    return (unsigned int)(
        logical + (buffer->gap_end - buffer->gap_start)
    );
}

#ifndef S64_REU_PUBLISHER_READ_ONLY
#ifdef S64_INDEPENDENT_EDITOR
unsigned char s64_editor_scan[S64_REU_EDITOR_SCAN_CHUNK + S64_REU_EDITOR_SCAN_OVERLAP];
#endif

static int move_gap(S64Buffer* buffer, unsigned int position, unsigned char use_scan)
{
    unsigned int distance, chunk, low, high;
    unsigned char* scratch = reu_window;
    unsigned char capacity = S64_REU_WINDOW_SIZE;
    unsigned char left = buffer->gap_start > position;

#ifdef S64_INDEPENDENT_EDITOR
    /* The 255-byte scan array is the largest scratch that fits the byte count.
     * Block insertion may already be using it as its input, so
     * only callers without a live scan-array block may move through it. The
     * larger scratch cuts REU calls per byte moved. */
    if (use_scan) {
        scratch = s64_editor_scan;
        capacity = sizeof(s64_editor_scan);
    }
#else
    (void)use_scan;
#endif
    invalidate_window(buffer);
    if (buffer->gap_start == buffer->gap_end) {
        /* With no free space the text is contiguous at every gap position. */
        if (position > S64_BUFFER_CAPACITY) return 0;
        buffer->gap_start = position;
        buffer->gap_end = position;
        return 1;
    }
    distance = left ? buffer->gap_start - position : position - buffer->gap_start;
    while (distance) {
        chunk = distance > capacity ? capacity : distance;
        low = buffer->gap_start;
        high = buffer->gap_end;
        if (left) {
            low -= chunk;
            high -= chunk;
        }
        if (!s64_reu_load(document_bank, left ? low : high, scratch, chunk)
            || !s64_reu_store(document_bank, left ? high : low, scratch, chunk)) {
            return 0;
        }
        buffer->gap_start = left ? low : low + chunk;
        buffer->gap_end = left ? high : high + chunk;
        distance -= chunk;
    }
    return 1;
}
#endif

static unsigned char load_window(
    const S64Buffer* buffer,
    unsigned int physical
)
{
    unsigned int count;
    unsigned int start;

    if (physical >= S64_BUFFER_CAPACITY) {
        return 0u;
    }

    /* Keep the window on a whole-size boundary so scans that step through
     * neighbouring characters reuse one transfer instead of reloading a
     * window per character. */
    start = physical & ~(S64_REU_WINDOW_SIZE - 1u);
    count = S64_BUFFER_CAPACITY - start;
    if (count > S64_REU_WINDOW_SIZE) {
        count = S64_REU_WINDOW_SIZE;
    }

    if (!s64_reu_load(
            document_bank,
            (uint16_t)start,
            reu_window,
            (uint16_t)count
        )) {
        s64_buffer_read_failed = 1u;
        reu_window_owner = 0;
        reu_window_length = 0u;
        return 0u;
    }

    reu_window_owner = buffer;
    reu_window_start = start;
    reu_window_length = (unsigned char)count;
    return 1u;
}

void s64_buffer_init(S64Buffer* buffer)
{
    s64_buffer_read_failed = 0u;
    buffer->gap_start = 0u;
    buffer->gap_end = S64_BUFFER_CAPACITY;
    buffer->cursor = 0u;
    invalidate_window(buffer);
}

unsigned int s64_buffer_length(const S64Buffer* buffer)
{
    return (unsigned int)(
        S64_BUFFER_CAPACITY - (buffer->gap_end - buffer->gap_start)
    );
}

#ifndef S64_REU_PUBLISHER_READ_ONLY
unsigned int s64_buffer_cursor(const S64Buffer* buffer)
{
    return buffer->cursor;
}
#endif

unsigned int s64_buffer_free(const S64Buffer* buffer)
{
    return (unsigned int)(buffer->gap_end - buffer->gap_start);
}

unsigned char s64_buffer_char_at(
    const S64Buffer* buffer,
    unsigned int index
)
{
    unsigned int physical;

    if (index >= s64_buffer_length(buffer)) {
        return 0u;
    }

    physical = physical_position(buffer, index);
    if (reu_window_owner != buffer
        || physical < reu_window_start
        || physical >= reu_window_start + reu_window_length) {
        if (!load_window(buffer, physical)) {
            return 0u;
        }
    }

    return reu_window[physical - reu_window_start];
}

unsigned int s64_buffer_read(
    const S64Buffer* buffer,
    unsigned int start,
    unsigned char* output,
    unsigned int capacity
)
{
    unsigned int length = s64_buffer_length(buffer);
    unsigned int count;
#ifdef S64_REU_PUBLISHER_READ_ONLY
    /* The read-only Publisher's document grows only at EOF. */
    unsigned int gap_size = 0u;
#else
    unsigned int first;
    unsigned int gap_size = buffer->gap_end - buffer->gap_start;
#endif

    if (output == 0 || capacity == 0u || start >= length) {
        return 0u;
    }

    count = length - start;
    if (count > capacity) {
        count = capacity;
    }

#ifndef S64_REU_PUBLISHER_READ_ONLY
    if (start < buffer->gap_start) {
        first = buffer->gap_start - start;
        if (first > count) {
            first = count;
        }

        if (!s64_reu_load(
                document_bank,
                (uint16_t)start,
                output,
                (uint16_t)first
            )) {
            goto read_failed;
        }

        if (first < count
            && !s64_reu_load(
                document_bank,
                (uint16_t)buffer->gap_end,
                output + first,
                (uint16_t)(count - first)
            )) {
            goto read_failed;
        }
        return count;
    }
#endif
    if (!s64_reu_load(
            document_bank,
            (uint16_t)(start + gap_size),
            output,
            (uint16_t)count
        )) {
        goto read_failed;
    }

    return count;

read_failed:
    s64_buffer_read_failed = 1u;
    return 0u;
}

#ifndef S64_REU_PUBLISHER_READ_ONLY
unsigned int s64_buffer_find_byte(
    const S64Buffer* buffer,
    unsigned int start,
    unsigned char value
)
{
    unsigned int length = s64_buffer_length(buffer);
#ifdef S64_INDEPENDENT_EDITOR
    unsigned char* scratch = s64_editor_scan;
#else
    unsigned char* scratch = reu_window;
#endif
    unsigned int limit = S64_REU_WINDOW_SIZE;

    invalidate_window(buffer);
    while (start < length) {
        unsigned int count = length - start;
        const unsigned char* found;

        if (count > limit) count = limit;
        if (s64_buffer_read(
                buffer,
                start,
                scratch,
                count
            ) != count) {
            return length;
        }

        found = memchr(scratch, value, count);
        if (found != 0) return start + (unsigned int)(found - scratch);
        start += count;
#ifdef S64_INDEPENDENT_EDITOR
        limit = sizeof(s64_editor_scan);
#endif
    }

    return length;
}
#endif

#ifdef S64_INDEPENDENT_EDITOR
unsigned int s64_buffer_line_start(const S64Buffer* buffer, unsigned int position)
{
    unsigned int limit = S64_REU_WINDOW_SIZE;
    unsigned int end = position;

    while (end != 0u) {
        unsigned int count = end < limit ? end : limit;
        unsigned int start = end - count;

        if (s64_buffer_read(buffer, start, s64_editor_scan, count) != count) return position;
        while (count != 0u) {
            --count;
            if (s64_editor_scan[count] == '\n') return start + count + 1u;
        }
        end = start;
        limit = sizeof(s64_editor_scan);
    }
    return 0u;
}
#endif

int s64_buffer_move_cursor(S64Buffer* buffer, unsigned int position)
{
    if (position > s64_buffer_length(buffer)) {
        return 0;
    }

    buffer->cursor = position;
    return 1;
}

#ifndef S64_REU_PUBLISHER_READ_ONLY
int s64_buffer_insert(S64Buffer* buffer, unsigned char value)
{
    if (edit_read_error(buffer) || buffer->gap_start == buffer->gap_end) {
        return 0;
    }
    if (buffer->gap_start != buffer->cursor
        && !move_gap(buffer, buffer->cursor, 1u)) {
        return 0;
    }

    invalidate_window(buffer);
    reu_insert_value = value;
    if (!s64_reu_store(
            document_bank,
            (uint16_t)buffer->gap_start,
            &reu_insert_value,
            1u
        )) {
        return 0;
    }

    ++buffer->gap_start;
    ++buffer->cursor;
    return 1;
}
#endif

/* The retained managed Publisher streams imports with single-byte insert.
 * Its linked object map has no callers of the Editor range mutations. */
#ifndef S64_CODE_ASSET_PUBLISHER
static int store_at_gap(S64Buffer* buffer, const unsigned char* data, unsigned int length)
{
    if (length == 0u) return 1;
    if (data == 0 || length > s64_buffer_free(buffer)) return 0;
    invalidate_window(buffer);
    if (!s64_reu_store(document_bank, (uint16_t)buffer->gap_start,
            data, (uint16_t)length)) return 0;
    buffer->gap_start += length;
    buffer->cursor = buffer->gap_start;
    return 1;
}

int s64_buffer_append(S64Buffer* buffer, const unsigned char* data, unsigned int length)
{
    if (s64_buffer_read_error(buffer) || buffer == 0 || buffer->gap_end != S64_BUFFER_CAPACITY
        || buffer->cursor != buffer->gap_start) return 0;
    return store_at_gap(buffer, data, length);
}

#ifndef S64_STORAGE_READ_ONLY
#ifdef S64_INDEPENDENT_EDITOR
int s64_buffer_prepare_insert(S64Buffer* buffer)
{
    return !s64_buffer_read_error(buffer) && (buffer->gap_start == buffer->cursor
        || move_gap(buffer, buffer->cursor, 1u));
}
#endif

int s64_buffer_insert_bytes(S64Buffer* buffer, const unsigned char* data, unsigned int length)
{
    if (s64_buffer_read_error(buffer) || length > s64_buffer_free(buffer)) return 0;
    if (buffer->gap_start != buffer->cursor && !move_gap(buffer, buffer->cursor, 0u)) return 0;
    return store_at_gap(buffer, data, length);
}

int s64_buffer_overwrite_bytes(S64Buffer* buffer, const unsigned char* data, unsigned int length)
{
    unsigned int cursor = buffer->cursor;
    unsigned int size = s64_buffer_length(buffer);
    unsigned int prefix;

    if (s64_buffer_read_error(buffer) || data == 0 || cursor > size || length > size - cursor)
        return 0;
    invalidate_window(buffer);

    if (cursor < buffer->gap_start) {
        prefix = buffer->gap_start - cursor;
        if (prefix > length) prefix = length;
        if (prefix != 0u && !s64_reu_store(document_bank, cursor, data, prefix)) return 0;
        cursor += prefix;
        buffer->cursor = cursor;
        data += prefix;
        length -= prefix;
    }
    if (length != 0u && !s64_reu_store(
            document_bank, physical_position(buffer, cursor), data, length)) return 0;
    buffer->cursor = cursor + length;
    return 1;
}

/* Editor prompt/batch bytes never alias the shared scan buffer, so the move
 * may reuse it. Commit the logical range only after the single store. */
int s64_buffer_replace_bytes(
    S64Buffer* buffer,
    unsigned int start,
    unsigned int end,
    const unsigned char* data,
    unsigned int length
)
{
    if (buffer == 0 || s64_buffer_read_error(buffer)
        || start >= end || end > s64_buffer_length(buffer)) {
        return 0;
    }
    if (length > s64_buffer_free(buffer) + (end - start)) return 0;
    if (length != 0u && data == 0) return 0;

    if (buffer->gap_start != start && !move_gap(buffer, start, 1u)) return 0;
    invalidate_window(buffer);
    if (length != 0u
        && !s64_reu_store(
            document_bank, (uint16_t)start, data, (uint16_t)length
        )) {
        return 0;
    }

    buffer->gap_start = start + length;
    buffer->gap_end += end - start;
    buffer->cursor = buffer->gap_start;
    return 1;
}

/* The shipping Editor calls replacement only from its MODEL overlay. */
#if defined(__CC65__) && defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (push, "MODEL_CODE")
#endif
int s64_buffer_replace_with_byte(
    S64Buffer* buffer, unsigned int start, unsigned int end, unsigned char value
)
{
    unsigned int destination;

    if (s64_buffer_read_error(buffer) || start >= end || end > s64_buffer_length(buffer)) {
        return 0;
    }
    if (end - start > 1u && buffer->gap_start != start && !move_gap(buffer, start, 1u)) {
        return 0;
    }
    destination = physical_position(buffer, end - 1u);
    invalidate_window(buffer);
    reu_insert_value = value;
    if (!s64_reu_store(document_bank, (uint16_t)destination, &reu_insert_value, 1u)) {
        return 0;
    }

    /* Keep the replacement as the first byte after the gap. Commit the range
     * only after the write, so a failed store leaves the original span live. */
    if (end - start > 1u) {
        buffer->gap_end = destination;
    }
    buffer->cursor = start + 1u;
    return 1;
}
#if defined(__CC65__) && defined(S64_MANAGED_OVERLAY) && defined(S64_INDEPENDENT_EDITOR)
#pragma code-name (pop)
#endif
#endif

#ifndef S64_REU_PUBLISHER_READ_ONLY
int s64_buffer_backspace(S64Buffer* buffer)
{
    if (edit_read_error(buffer) || buffer->cursor == 0u) {
        return 0;
    }
    if (buffer->gap_start != buffer->cursor
        && !move_gap(buffer, buffer->cursor, 1u)) {
        return 0;
    }

    invalidate_window(buffer);
    --buffer->gap_start;
    --buffer->cursor;
    return 1;
}

int s64_buffer_delete(S64Buffer* buffer)
{
    if (edit_read_error(buffer) || buffer->cursor >= s64_buffer_length(buffer)) {
        return 0;
    }
    if (buffer->gap_start != buffer->cursor
        && !move_gap(buffer, buffer->cursor, 1u)) {
        return 0;
    }

    invalidate_window(buffer);
    ++buffer->gap_end;
    return 1;
}

int s64_buffer_delete_range(
    S64Buffer* buffer,
    unsigned int start,
    unsigned int end
)
{
    unsigned int length = s64_buffer_length(buffer);

    if (edit_read_error(buffer) || start > end || end > length) {
        return 0;
    }

    if (start == end) {
        return 1;
    }

    if (buffer->gap_start != start
        && !move_gap(buffer, start, 1u)) {
        return 0;
    }

    invalidate_window(buffer);
    buffer->gap_end = (unsigned int)(buffer->gap_end + (end - start));
    buffer->cursor = start;
    return 1;
}
#endif
#endif
