#include "document.h"
#include "charset.h"

#include <limits.h>
#include <string.h>

#define S64_DOCUMENT_WIRE_CHUNK 64u
#ifdef S64_INDEPENDENT_EDITOR
#include "platform/dos.h"
#if defined(S64_MANAGED_OVERLAY)
#include "platform/basic_return.h"
/* Save runs between startup and teardown and can reuse their workspace.
 * The preserved BASIC return snapshot lives beyond this transfer buffer. */
typedef char S64SaveWorkspaceFits[S64_BASIC_RETURN_WORKSPACE_SIZE - S64_DOS_WRITE_CHUNK + 1];
#define write_chunk S64_BASIC_RETURN_WORKSPACE
#else
static uint8_t write_chunk[S64_DOS_WRITE_CHUNK];
#endif
#define WRITE_CHUNK_SIZE S64_DOS_WRITE_CHUNK
#else
#define write_chunk wire_chunk
#define WRITE_CHUNK_SIZE S64_DOCUMENT_WIRE_CHUNK
#endif

static uint8_t wire_chunk[S64_DOCUMENT_WIRE_CHUNK];

#ifndef S64_DOCUMENT_8TML
static void format_int32(int32_t value, char* output)
{
    char digits[10];
    uint32_t magnitude;
    uint8_t count = 0u;

    if (value < 0) {
        *output++ = '-';
        magnitude = (uint32_t)(-(value + 1));
        ++magnitude;
    } else {
        magnitude = (uint32_t)value;
    }

    do {
        digits[count++] = (char)('0' + (magnitude % 10u));
        magnitude /= 10u;
    } while (magnitude != 0u);

    while (count != 0u) {
        *output++ = digits[--count];
    }
    *output = '\0';
}


static uint8_t native_string_wire_valid(const char* text)
{
    uint8_t wire;

    if (text == 0) return 0u;

    while (*text != '\0') {
        if (!s64_charset_native_to_ascii((uint8_t)*text, &wire)) return 0u;
        ++text;
    }
    return 1u;
}

static uint8_t native_body_wire_valid(const S64Buffer* body)
{
    unsigned int i;
    uint8_t wire;

    if (body == 0) return 0u;

    for (i = 0u; i < s64_buffer_length(body); ++i) {
        if (!s64_charset_native_to_ascii(s64_buffer_char_at(body, i), &wire)) return 0u;
    }
    return 1u;
}

#endif

#ifndef S64_STORAGE_READ_ONLY
/* The source-only Publisher neither edits nor reconstructs metadata. */
static uint8_t copy_text(char* destination, uint16_t capacity, const char* source)
{
    uint16_t length = 0u;

    if (destination == 0 || source == 0 || capacity == 0u) {
        return 0u;
    }

    while (source[length] != '\0') {
        if (source[length] == '\r' || source[length] == '\n' || length + 1u >= capacity) {
            return 0u;
        }
        ++length;
    }

    memcpy(destination, source, length + 1u);
    return 1u;
}
#endif

#ifndef S64_DOCUMENT_8TML
static uint8_t header_text_valid(const char* text, uint16_t capacity, uint8_t allow_empty)
{
    uint16_t i;

    if (text == 0 || capacity == 0u) {
        return 0u;
    }

    for (i = 0u; i < capacity; ++i) {
        if (text[i] == '\0') {
            return allow_empty || i != 0u;
        }
        if (text[i] == '\r' || text[i] == '\n') {
            return 0u;
        }
    }

    return 0u;
}

#endif

int s64_document_slug_valid(const char* slug)
{
    uint16_t i;
    uint8_t expect_alnum = 1u;

    if (slug == 0 || slug[0] == '\0') {
        return 0u;
    }

    for (i = 0u; i < S64_DOCUMENT_SLUG_CAPACITY; ++i) {
        if (slug[i] == '\0') {
            return !expect_alnum;
        }
        if ((slug[i] >= 'a' && slug[i] <= 'z') || (slug[i] >= '0' && slug[i] <= '9')) {
            expect_alnum = 0u;
        } else if (slug[i] == '-' && !expect_alnum) {
            expect_alnum = 1u;
        } else {
            return 0u;
        }
    }

    return 0u;
}

#ifndef S64_DOCUMENT_8TML
static uint8_t emit(S64DocumentSink sink, void* context, const char* text)
{
    size_t length = strlen(text);
    size_t offset = 0u;
    uint16_t chunk;
    uint16_t i;

    while (offset < length) {
        chunk = (uint16_t)(length - offset);
        if (chunk > S64_DOCUMENT_WIRE_CHUNK) {
            chunk = S64_DOCUMENT_WIRE_CHUNK;
        }

        for (i = 0u; i < chunk; ++i) {
            if (!s64_charset_native_to_ascii((uint8_t)text[offset + i], &wire_chunk[i])) {
                return 0u;
            }
        }
        if (!sink(wire_chunk, chunk, context)) return 0u;
        offset += chunk;
    }

    return 1u;
}

#endif

#ifdef S64_STORAGE_READ_ONLY
/* Source-only Publisher keeps its compact read-only path. */
void s64_document_init(S64Document* document, S64Buffer* body)
{
    if (document == 0) {
        return;
    }

    document->type = S64_DOCUMENT_PAGE;
    document->kind = S64_DOCUMENT_KIND_8TML;
    document->slug[0] = '\0';
    document->title[0] = '\0';
    document->status = S64_DOCUMENT_DRAFT;
    document->date[0] = '\0';
    document->order = 0;
    document->body = body;
#ifdef S64_INDEPENDENT_EDITOR
    if (body != 0 && s64_buffer_length(body) == 0u) {
        const char* initial = "---\n8tml: 1\ntitle: Untitled\n---\n";
        while (*initial != '\0') (void)s64_buffer_insert(body, (uint8_t)*initial++);
        /* Start typing in the body; the header remains editable above it. */
    }
#endif
}

#else
void s64_document_init_kind(S64Document* document, S64Buffer* body, S64DocumentKind kind)
{
    if (document == 0) {
        return;
    }

    document->type = S64_DOCUMENT_PAGE;
    document->kind = kind;
    document->slug[0] = '\0';
    document->title[0] = '\0';
    document->status = S64_DOCUMENT_DRAFT;
    document->date[0] = '\0';
    document->order = 0;
    document->body = body;
#ifdef S64_INDEPENDENT_EDITOR
    if (kind == S64_DOCUMENT_KIND_8TML && body != 0 && s64_buffer_length(body) == 0u) {
        const char* initial = "---\n8tml: 1\ntitle: Untitled\n---\n";
        while (*initial != '\0') (void)s64_buffer_insert(body, (uint8_t)*initial++);
        /* Start typing in the body; the header remains editable above it. */
    }
#endif
}

void s64_document_init(S64Document* document, S64Buffer* body)
{
    s64_document_init_kind(document, body, S64_DOCUMENT_KIND_8TML);
}

#endif

#ifndef S64_STORAGE_READ_ONLY
int s64_document_set_slug(S64Document* document, const char* slug)
{
    if (document == 0 || !s64_document_slug_valid(slug)) {
        return 0;
    }
    return copy_text(document->slug, S64_DOCUMENT_SLUG_CAPACITY, slug);
}

int s64_document_set_title(S64Document* document, const char* title)
{
    if (document == 0 || title == 0 || *title == '\0') {
        return 0;
    }
    return copy_text(document->title, S64_DOCUMENT_TITLE_CAPACITY, title);
}

int s64_document_set_date(S64Document* document, const char* date)
{
    if (document == 0) {
        return 0;
    }
    return copy_text(document->date, S64_DOCUMENT_DATE_CAPACITY, date);
}
#endif

const char* s64_document_type_name(S64DocumentType type)
{
    if (type == S64_DOCUMENT_PAGE) return "page";
    if (type == S64_DOCUMENT_POST) return "post";
    return 0;
}

const char* s64_document_status_name(S64DocumentStatus status)
{
    if (status == S64_DOCUMENT_DRAFT) return "draft";
    if (status == S64_DOCUMENT_PUBLISHED) return "published";
    return 0;
}

int s64_document_type_from_name(const char* name, S64DocumentType* type)
{
    if (name == 0 || type == 0) return 0;
    if (strcmp(name, "page") == 0) {
        *type = S64_DOCUMENT_PAGE;
        return 1;
    }
    if (strcmp(name, "post") == 0) {
        *type = S64_DOCUMENT_POST;
        return 1;
    }
    return 0;
}

int s64_document_status_from_name(const char* name, S64DocumentStatus* status)
{
    if (name == 0 || status == 0) return 0;
    if (strcmp(name, "draft") == 0) {
        *status = S64_DOCUMENT_DRAFT;
        return 1;
    }
    if (strcmp(name, "published") == 0) {
        *status = S64_DOCUMENT_PUBLISHED;
        return 1;
    }
    return 0;
}

#ifndef S64_DOCUMENT_8TML
#define S64_WIRE_PHASE_VERSION 0u
#define S64_WIRE_PHASE_HEADERS 1u
#define S64_WIRE_PHASE_BODY 2u

#define S64_WIRE_SEEN_TYPE   0x01u
#define S64_WIRE_SEEN_SLUG   0x02u
#define S64_WIRE_SEEN_TITLE  0x04u
#define S64_WIRE_SEEN_STATUS 0x08u
#define S64_WIRE_SEEN_DATE   0x10u
#define S64_WIRE_SEEN_ORDER  0x20u
#define S64_WIRE_SEEN_REQUIRED 0x3Fu

static uint8_t parse_order(const char* text, int32_t* value)
{
    uint8_t negative = 0u;
    uint8_t digits = 0u;
    uint32_t magnitude = 0u;
    uint32_t limit;
    uint8_t digit;

    if (text == 0 || value == 0) return 0u;

    if (*text == '-') {
        negative = 1u;
        ++text;
    } else if (*text == '+') {
        ++text;
    }

    limit = negative ? 2147483648UL : 2147483647UL;
    while (*text >= '0' && *text <= '9') {
        digit = (uint8_t)(*text - '0');
        if (magnitude > (limit - digit) / 10u) return 0u;
        magnitude = magnitude * 10u + digit;
        ++digits;
        ++text;
    }

    if (digits == 0u || *text != '\0') return 0u;

    if (negative) {
        if (magnitude == 2147483648UL) {
            *value = (int32_t)INT32_MIN;
        } else {
            *value = -(int32_t)magnitude;
        }
    } else {
        *value = (int32_t)magnitude;
    }
    return 1u;
}

static uint8_t parse_wire_header(S64DocumentWireReader* reader)
{
    char* colon;
    char* value;
    uint8_t bit = 0u;

    colon = strchr(reader->line, ':');
    if (colon == 0 || colon[1] != ' ') return 0u;

    *colon = '\0';
    value = colon + 2;

    if (strcmp(reader->line, "Type") == 0) {
        bit = S64_WIRE_SEEN_TYPE;
        if (!s64_document_type_from_name(value, &reader->document->type)) return 0u;
    } else if (strcmp(reader->line, "Slug") == 0) {
        bit = S64_WIRE_SEEN_SLUG;
        if (!s64_document_set_slug(reader->document, value)) return 0u;
    } else if (strcmp(reader->line, "Title") == 0) {
        bit = S64_WIRE_SEEN_TITLE;
        if (!s64_document_set_title(reader->document, value)) return 0u;
    } else if (strcmp(reader->line, "Status") == 0) {
        bit = S64_WIRE_SEEN_STATUS;
        if (!s64_document_status_from_name(value, &reader->document->status)) return 0u;
    } else if (strcmp(reader->line, "Date") == 0) {
        bit = S64_WIRE_SEEN_DATE;
        if (!s64_document_set_date(reader->document, value)) return 0u;
    } else if (strcmp(reader->line, "Order") == 0) {
        bit = S64_WIRE_SEEN_ORDER;
        if (!parse_order(value, &reader->document->order)) return 0u;
    } else {
        return 1u;
    }

    if ((reader->seen & bit) != 0u) return 0u;
    reader->seen = (uint8_t)(reader->seen | bit);
    return 1u;
}

static uint8_t finish_wire_line(S64DocumentWireReader* reader)
{
    reader->line[reader->line_length] = '\0';

    if (reader->phase == S64_WIRE_PHASE_VERSION) {
        if (strcmp(reader->line, "SEE64YOU/1") != 0) return 0u;
        reader->phase = S64_WIRE_PHASE_HEADERS;
    } else if (reader->phase == S64_WIRE_PHASE_HEADERS) {
        if (reader->line_length == 0u) {
            if (reader->seen != S64_WIRE_SEEN_REQUIRED) return 0u;
            reader->phase = S64_WIRE_PHASE_BODY;
        } else if (!parse_wire_header(reader)) {
            return 0u;
        }
    }

    reader->line_length = 0u;
    return 1u;
}

void s64_document_wire_reader_init(S64DocumentWireReader* reader, S64Document* document)
{
    if (reader == 0) return;

    reader->document = document;
    reader->line_length = 0u;
    reader->phase = S64_WIRE_PHASE_VERSION;
    reader->seen = 0u;
    reader->result = S64_DOCUMENT_OK;

    if (document == 0 || document->body == 0) {
        reader->result = S64_DOCUMENT_INVALID_ARGUMENT;
        return;
    }

    s64_buffer_init(document->body);
    s64_document_init(document, document->body);
}

uint8_t s64_document_wire_reader_write(
    const uint8_t* data,
    uint16_t length,
    void* context
)
{
    S64DocumentWireReader* reader = (S64DocumentWireReader*)context;
    uint16_t i;
    uint8_t byte;

    if (reader == 0 || (length != 0u && data == 0)
        || reader->result != S64_DOCUMENT_OK) {
        return 0u;
    }

    for (i = 0u; i < length; ++i) {
        if (!s64_charset_ascii_to_native(data[i], &byte)) {
            reader->result = S64_DOCUMENT_INVALID_METADATA;
            return 0u;
        }

        if (reader->phase == S64_WIRE_PHASE_BODY) {
            if (!s64_buffer_insert(reader->document->body, byte)) {
                reader->result = S64_DOCUMENT_SINK_ERROR;
                return 0u;
            }
            continue;
        }

        if (byte == '\r') continue;

        if (byte == '\n') {
            if (!finish_wire_line(reader)) {
                reader->result = S64_DOCUMENT_INVALID_METADATA;
                return 0u;
            }
            continue;
        }

        if (reader->line_length + 1u >= S64_DOCUMENT_WIRE_LINE_CAPACITY) {
            reader->result = S64_DOCUMENT_INVALID_METADATA;
            return 0u;
        }
        reader->line[reader->line_length++] = (char)byte;
    }

    return 1u;
}

S64DocumentResult s64_document_wire_reader_finish(S64DocumentWireReader* reader)
{
    if (reader == 0 || reader->document == 0 || reader->document->body == 0) {
        return S64_DOCUMENT_INVALID_ARGUMENT;
    }
    if (reader->result != S64_DOCUMENT_OK) {
        s64_buffer_init(reader->document->body);
        s64_document_init(reader->document, reader->document->body);
        return reader->result;
    }
    if (reader->phase != S64_WIRE_PHASE_BODY) {
        reader->result = S64_DOCUMENT_INVALID_METADATA;
        s64_buffer_init(reader->document->body);
        s64_document_init(reader->document, reader->document->body);
        return reader->result;
    }

    (void)s64_buffer_move_cursor(reader->document->body, 0u);
    return S64_DOCUMENT_OK;
}

S64DocumentResult s64_document_write_wire(
    const S64Document* document,
    S64DocumentSink sink,
    void* context
)
{
    const char* type;
    const char* status;
    unsigned int body_length;
    unsigned int offset = 0u;
    uint16_t chunk;
    uint16_t i;
    char order[16];

    if (document == 0 || document->body == 0 || sink == 0) {
        return S64_DOCUMENT_INVALID_ARGUMENT;
    }

    type = s64_document_type_name(document->type);
    status = s64_document_status_name(document->status);
    if (type == 0 || status == 0 || !s64_document_slug_valid(document->slug)
        || !header_text_valid(document->title, S64_DOCUMENT_TITLE_CAPACITY, 0u)
        || !header_text_valid(document->date, S64_DOCUMENT_DATE_CAPACITY, 1u)
        || !native_string_wire_valid(document->slug)
        || !native_string_wire_valid(document->title)
        || !native_string_wire_valid(document->date)
        || !native_body_wire_valid(document->body)) {
        return S64_DOCUMENT_INVALID_METADATA;
    }

    if (!emit(sink, context, "SEE64YOU/1\nType: ")
        || !emit(sink, context, type)
        || !emit(sink, context, "\nSlug: ")
        || !emit(sink, context, document->slug)
        || !emit(sink, context, "\nTitle: ")
        || !emit(sink, context, document->title)
        || !emit(sink, context, "\nStatus: ")
        || !emit(sink, context, status)
        || !emit(sink, context, "\nDate: ")
        || !emit(sink, context, document->date)
        || !emit(sink, context, "\nOrder: ")) {
        return S64_DOCUMENT_SINK_ERROR;
    }

    format_int32(document->order, order);
    if (!emit(sink, context, order) || !emit(sink, context, "\n\n")) {
        return S64_DOCUMENT_SINK_ERROR;
    }

    body_length = s64_buffer_length(document->body);
    while (offset < body_length) {
        chunk = (uint16_t)(body_length - offset);
        if (chunk > S64_DOCUMENT_WIRE_CHUNK) {
            chunk = S64_DOCUMENT_WIRE_CHUNK;
        }
        for (i = 0u; i < chunk; ++i) {
            if (!s64_charset_native_to_ascii(
                    s64_buffer_char_at(document->body, offset + i),
                    &wire_chunk[i]
                )) {
                return S64_DOCUMENT_INVALID_METADATA;
            }
        }
        if (!sink(wire_chunk, chunk, context)) {
            return S64_DOCUMENT_SINK_ERROR;
        }
        offset += chunk;
    }

    return S64_DOCUMENT_OK;
}

#else

/* Editor and Publisher keep literal source, including the header. Never reconstruct
 * metadata or interpret markup on a disk round trip. */
static uint8_t source_byte(const S64Buffer* body, unsigned int position)
{
    uint8_t byte = 0u;
    (void)s64_charset_native_to_ascii(s64_buffer_char_at(body, position), &byte);
    return byte;
}

/* The native bytes and their wire equivalents occupy the same space. */
static uint8_t read_wire_chunk(const S64Buffer* body, unsigned int offset,
    uint8_t* bytes, unsigned int count, uint8_t validate_only)
{
    if (s64_buffer_read(body, offset, bytes, count) != count
        || s64_buffer_read_error(body)) return 0u;
    if (validate_only) return s64_charset_source_valid(bytes, count);
#ifdef S64_INDEPENDENT_EDITOR
    while (count > S64_DOCUMENT_WIRE_CHUNK) {
        if (!s64_charset_source_to_ascii(bytes, S64_DOCUMENT_WIRE_CHUNK)) return 0u;
        bytes += S64_DOCUMENT_WIRE_CHUNK;
        count -= S64_DOCUMENT_WIRE_CHUNK;
    }
#endif
    return s64_charset_source_to_ascii(bytes, (uint8_t)count);
}

static uint8_t source_valid(const S64Document* document, uint8_t* scratch,
    unsigned int scratch_capacity)
{
    const S64Buffer* body = document->body;
    unsigned int length = s64_buffer_length(body);
    unsigned int start = 4u;
    unsigned int end;
    unsigned int position;
    unsigned int colon;
    unsigned int count;
    uint8_t version_key;
    uint8_t version_seen = 0u;
    uint8_t header_closed = 0u;

    for (position = 0u; position < length; position += count) {
        count = length - position;
        if (count > scratch_capacity) count = scratch_capacity;
        if (!read_wire_chunk(body, position, scratch, count, 1u)) return 0u;
    }
    if (s64_buffer_read_error(body)) return 0u;
    if (document->kind == S64_DOCUMENT_KIND_8SS
        || document->kind == S64_DOCUMENT_KIND_TEXT) return 1u;
    if (document->kind != S64_DOCUMENT_KIND_8TML) return 0u;
    if (length < 4u || source_byte(body, 0u) != 45u
        || source_byte(body, 1u) != 45u || source_byte(body, 2u) != 45u
        || source_byte(body, 3u) != 10u) return 0u;

    while (start < length && !header_closed) {
        end = start;
        while (end < length && source_byte(body, end) != 10u) ++end;
        if (end - start == 3u && source_byte(body, start) == 45u
            && source_byte(body, start + 1u) == 45u
            && source_byte(body, start + 2u) == 45u) {
            header_closed = 1u;
        } else if (end != start && source_byte(body, start) != 35u) {
            colon = start;
            while (colon < end && source_byte(body, colon) != 58u) ++colon;
            if (colon == start || colon == end) return 0u;
            version_key = colon - start == 4u && source_byte(body, start) == 56u
                && (source_byte(body, start + 1u) | 32u) == 116u
                && (source_byte(body, start + 2u) | 32u) == 109u
                && (source_byte(body, start + 3u) | 32u) == 108u;
            if (!version_key && !version_seen) return 0u;
            if (version_key) {
                position = colon + 1u;
                while (position < end && (source_byte(body, position) == 32u
                    || source_byte(body, position) == 9u)) ++position;
                if (position == end || source_byte(body, position++) != 49u) return 0u;
                while (position < end && (source_byte(body, position) == 32u
                    || source_byte(body, position) == 9u)) ++position;
                if (position != end) return 0u;
                version_seen = 1u;
            }
        }
        start = end + 1u;
    }
    return version_seen && header_closed && !s64_buffer_read_error(body);
}

void s64_document_wire_reader_init(S64DocumentWireReader* reader, S64Document* document)
{
    if (reader == 0) return;
    reader->document = document;
    reader->seen = 0u; /* previous input byte was CR */
    reader->result = S64_DOCUMENT_INVALID_ARGUMENT;
    if (document == 0 || document->body == 0) return;
#ifdef S64_STORAGE_READ_ONLY
    {
        S64DocumentKind kind = document->kind;
        s64_document_init(document, document->body);
        document->kind = kind;
        s64_buffer_init(document->body);
    }
#else
    {
        S64DocumentKind kind = document->kind;
        s64_document_init_kind(document, document->body, kind);
        s64_buffer_init(document->body);
    }
#endif
    reader->result = S64_DOCUMENT_OK;
}

static uint8_t append_ascii_source(S64DocumentWireReader* reader, uint8_t length)
{
    if (!s64_charset_source_from_ascii(wire_chunk, length)) {
        reader->result = S64_DOCUMENT_INVALID_METADATA;
        return 0u;
    }
    if (!s64_buffer_append(reader->document->body, wire_chunk, length)) {
        reader->result = S64_DOCUMENT_SINK_ERROR;
        return 0u;
    }
    return 1u;
}

uint8_t s64_document_wire_reader_write(const uint8_t* data, uint16_t length, void* context)
{
    S64DocumentWireReader* reader = (S64DocumentWireReader*)context;
    uint16_t i;
    uint8_t byte;
    uint8_t count;
    uint8_t used = 0u;
    if (reader == 0 || (length != 0u && data == 0)
        || reader->result != S64_DOCUMENT_OK) return 0u;
    /* A normal LF chunk needs no newline translation. A trailing CR from the
     * previous call still needs to be paired with a leading LF here. */
    while (length != 0u && !reader->seen) {
        count = length > sizeof(wire_chunk) ? sizeof(wire_chunk) : (uint8_t)length;
        if (memchr(data, 13u, count) != 0) break;
        memcpy(wire_chunk, data, count);
        if (!append_ascii_source(reader, count)) return 0u;
        data += count;
        length -= count;
    }
    for (i = 0u; i < length; ++i) {
        byte = data[i];
        if (byte == 10u && reader->seen) {
            reader->seen = 0u;
            continue;
        }
        reader->seen = byte == 13u;
        wire_chunk[used++] = byte == 13u ? 10u : byte;
        if (used == S64_DOCUMENT_WIRE_CHUNK) {
            if (!append_ascii_source(reader, used)) return 0u;
            used = 0u;
        }
    }
    return used == 0u || append_ascii_source(reader, used);
}

S64DocumentResult s64_document_wire_reader_finish(S64DocumentWireReader* reader)
{
    if (reader == 0 || reader->document == 0 || reader->document->body == 0)
        return S64_DOCUMENT_INVALID_ARGUMENT;
    if (reader->result == S64_DOCUMENT_OK
        && !source_valid(reader->document, wire_chunk, sizeof(wire_chunk)))
        reader->result = S64_DOCUMENT_INVALID_METADATA;
    if (reader->result != S64_DOCUMENT_OK) s64_buffer_init(reader->document->body);
    (void)s64_buffer_move_cursor(reader->document->body, 0u);
    return reader->result;
}

#ifndef S64_STORAGE_READ_ONLY
S64DocumentResult s64_document_check_source(const S64Document* document)
{
    return source_valid(document, wire_chunk, sizeof(wire_chunk))
        ? S64_DOCUMENT_OK : S64_DOCUMENT_INVALID_METADATA;
}
#endif

S64DocumentResult s64_document_write_wire(
    const S64Document* document, S64DocumentSink sink, void* context)
{
    unsigned int offset = 0u;
    unsigned int length;
    uint16_t chunk;
    if (document == 0 || document->body == 0 || sink == 0)
        return S64_DOCUMENT_INVALID_ARGUMENT;
    if (!source_valid(document, write_chunk, WRITE_CHUNK_SIZE))
        return S64_DOCUMENT_INVALID_METADATA;
    length = s64_buffer_length(document->body);
    while (offset < length) {
        chunk = length - offset > WRITE_CHUNK_SIZE
            ? WRITE_CHUNK_SIZE : (uint16_t)(length - offset);
        if (!read_wire_chunk(document->body, offset, write_chunk, chunk, 0u)
            || !sink(write_chunk, chunk, context)) return S64_DOCUMENT_SINK_ERROR;
        offset += chunk;
    }
    return S64_DOCUMENT_OK;
}
#endif
