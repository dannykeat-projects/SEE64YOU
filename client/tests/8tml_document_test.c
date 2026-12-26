#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __CC65__
#include <conio.h>
#endif
#include "document.h"
#include "charset.h"
#ifdef S64_REU_BUFFER
#include "platform/reu.h"
static uint8_t fake_reu[S64_BUFFER_CAPACITY];
static unsigned int load_calls, fail_load;
uint8_t s64_reu_store(uint8_t bank, uint16_t address, const void* source, uint16_t length)
{
    if (bank != S64_REU_DOCUMENT_BANK || (unsigned long)address + length > sizeof(fake_reu)) return 0u;
    memcpy(fake_reu + address, source, length);
    return 1u;
}
uint8_t s64_reu_load(uint8_t bank, uint16_t address, void* destination, uint16_t length)
{
    if (++load_calls == fail_load) return 0u;
    if (bank != S64_REU_DOCUMENT_BANK || (unsigned long)address + length > sizeof(fake_reu)) return 0u;
    memcpy(destination, fake_reu + address, length);
    return 1u;
}
#endif

static S64Buffer body;
static S64Document document;
static S64DocumentWireReader reader;
static uint8_t output[S64_BUFFER_CAPACITY];
static uint8_t input[512];
static unsigned int output_length;
static unsigned int sink_calls;
static const char* invalid_sources[] = {
    "", "plain text", "SEE64YOU/1\n", "---\n---\n",
    "---\ntitle: Wrong first key\n8tml: 1\n---\n",
    "---\n8tml: 2\n---\n", "---\n8tml: 1x\n---\n",
    "---\n8tml: 1\n8TmL: 2\n---\n",
    "---\n8tml: 1\n", "--- \n8tml: 1\n---\n",
    "---\n8tml: 1\nbad line\n---\n"
};

static void require(int condition, const char* message)
{
    if (condition) return;
#ifdef __CC65__
    cprintf("FAIL: %s\r\n", message);
    while (1) {}
#else
    fprintf(stderr, "FAIL: %s\n", message);
    exit(1);
#endif
}

static uint8_t collect(const uint8_t* data, uint16_t length, void* unused)
{
    (void)unused;
    ++sink_calls;
    if (length > sizeof(output) - output_length) return 0u;
    memcpy(output + output_length, data, length);
    output_length += length;
    return 1u;
}

static void save(void)
{
    output_length = 0u;
    sink_calls = 0u;
    require(s64_document_write_wire(&document, collect, 0) == S64_DOCUMENT_OK, "save source");
}

/* Literal fixtures are native strings under cc65, ASCII under the host. */
static unsigned int fixture(const char* text)
{
    unsigned int length = 0u;
    while (*text) {
        require(s64_charset_native_to_ascii((uint8_t)*text++, &input[length]), "fixture charset");
        ++length;
    }
    return length;
}

int main(void)
{
    unsigned int length;
    unsigned int split;
    unsigned int i;
    uint8_t native;
#ifndef __CC65__
    FILE* file;
#else
    clrscr();
    cprintf("8TML tests running\r\n");
#endif
    s64_buffer_init(&body);
    s64_document_init(&document, &body);
    require(s64_buffer_cursor(&body) == s64_buffer_length(&body), "new cursor starts in body");
    save();
    length = fixture("---\n8tml: 1\ntitle: Untitled\n---\n");
    require(length == output_length && !memcmp(input, output, length), "new empty document header");
#ifndef __CC65__
    file = fopen("client/build/8tml-empty.8tml", "wb");
    require(file != 0, "create validator fixture");
    require(fwrite(output, 1u, output_length, file) == output_length, "write validator fixture");
    require(!fclose(file), "close validator fixture");
#endif
    length = fixture("---\n# comment\n8TmL: \t1 \nX-Future:  A:B  \ntitle: Mixed CASE\n---\n<future x>Keep</future>\n:::future\nopaque\n:::\n");
    for (i = 32u; i <= 126u; ++i) input[length++] = (uint8_t)i;
    input[length++] = 9u;
    input[length++] = 10u;
    for (split = 0u; split <= length;
#ifdef __CC65__
         split += 17u) {
#else
         ++split) {
#endif
        s64_document_wire_reader_init(&reader, &document);
        require(s64_document_wire_reader_write(input, split, &reader), "first chunk");
        require(s64_document_wire_reader_write(input + split, length - split, &reader), "second chunk");
        require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK, "finish source");
        save();
        require(output_length == length && !memcmp(input, output, length), "literal metadata markup and printable ASCII");
    }
#ifdef __CC65__
    cprintf("ASCII roundtrip passed\r\n");
#endif
#ifndef __CC65__
    file = fopen("client/build/8tml-roundtrip.8tml", "wb");
    require(file != 0 && fwrite(output, 1u, output_length, file) == output_length, "write roundtrip fixture");
    require(!fclose(file), "close roundtrip fixture");
#endif
    length = fixture("---\r\n8tml: 1\rtitle: CRLF\r\n---\r\na\rb\r\nc\n");
    for (split = 0u; split <= length;
#ifdef __CC65__
         split += 3u) {
#else
         ++split) {
#endif
        s64_document_wire_reader_init(&reader, &document);
        require(s64_document_wire_reader_write(input, split, &reader), "CR first chunk");
        require(s64_document_wire_reader_write(input + split, length - split, &reader), "CR second chunk");
        require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK, "CR finish");
        save();
        for (i = 0u; i < output_length; ++i) require(output[i] != 13u, "LF output");
    }
    length = fixture("---\n8tml: 1\ntitle: CRLF\n---\na\nb\nc\n");
    require(output_length == length && !memcmp(input, output, length), "CR normalization exact");
#ifdef __CC65__
    cprintf("Newlines passed\r\n");
#endif

    for (split = 0u; split < sizeof(invalid_sources) / sizeof(invalid_sources[0]); ++split) {
        length = fixture(invalid_sources[split]);
        s64_document_wire_reader_init(&reader, &document);
        require(s64_document_wire_reader_write(input, length, &reader), "invalid header bytes readable");
        require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_INVALID_METADATA, "invalid header rejected");
        require(s64_buffer_length(&body) == 0u, "invalid header cleared");
    }
    for (i = 0u; i <= 255u; ++i) {
        if (i == 9u || i == 10u || i == 13u || (i >= 32u && i <= 126u)) continue;
        s64_document_wire_reader_init(&reader, &document);
        native = (uint8_t)i;
        require(!s64_document_wire_reader_write(&native, 1u, &reader), "invalid input byte rejected");
        require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_INVALID_METADATA, "invalid input result");
        require(s64_buffer_length(&body) == 0u, "invalid read cleared");
    }
    length = fixture("---\n8tml: 1\n---\n");
#ifdef __CC65__
    cprintf("Invalid input passed\r\n");
#endif
    s64_document_wire_reader_init(&reader, &document);
    require(s64_document_wire_reader_write(input, length, &reader), "capacity header");
    require(s64_charset_ascii_to_native(120u, &native), "capacity charset");
    while (s64_buffer_free(&body)) require(s64_buffer_insert(&body, native), "capacity fill");
    require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK, "full capacity valid");
    save();
    require(output_length == S64_BUFFER_CAPACITY, "full capacity exact length");
    require(!s64_buffer_insert(&body, native), "capacity guard");
    require(s64_buffer_move_cursor(&body, 0u), "invalid edit cursor");
    require(s64_buffer_delete(&body), "invalid edit removes delimiter");
    sink_calls = 0u;
    require(s64_document_write_wire(&document, collect, 0) == S64_DOCUMENT_INVALID_METADATA, "invalid edit rejected");
    require(sink_calls == 0u, "invalid source never reaches sink");

    /* One codec and text boundary for 8SS and ordinary text, no 8TML header. */
    {
        static const char* kinds[] = { "", "uninterpreted 8ss source\n", "README\nbody\n" };
        S64DocumentKind kind;
        for (kind = S64_DOCUMENT_KIND_8SS; kind <= S64_DOCUMENT_KIND_TEXT; ++kind) {
            s64_buffer_init(&body);
            s64_document_init_kind(&document, &body, kind);
            require(s64_buffer_length(&body) == 0u, "new non-8TML is empty");
            save();
            require(output_length == 0u && sink_calls == 0u, "zero-byte text saves");
            length = fixture(kinds[kind - 1u]);
            s64_document_wire_reader_init(&reader, &document);
            require(s64_document_wire_reader_write(input, length, &reader), "non-8TML source reads");
            require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK, "non-8TML source valid");
            require(document.kind == kind, "reader preserves selected format");
            save();
            require(output_length == length && !memcmp(output, input, length), "non-8TML exact roundtrip");
            memset(input, 'x', sizeof(input));
            s64_document_wire_reader_init(&reader, &document);
            for (i = 0u; i < S64_BUFFER_CAPACITY / sizeof(input); ++i)
                require(s64_document_wire_reader_write(input, sizeof(input), &reader),
                    "non-8TML maximum-size read");
            require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK,
                "non-8TML maximum-size valid");
            save();
            require(output_length == S64_BUFFER_CAPACITY, "non-8TML maximum-size saves");
            require(!s64_document_wire_reader_write(input, 1u, &reader),
                "non-8TML oversized read rejected");
            require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_SINK_ERROR,
                "non-8TML oversized read reported");
            for (i = 0u; i <= 255u; ++i) {
                if (i == 9u || i == 10u || i == 13u || (i >= 32u && i <= 126u)) continue;
                s64_document_wire_reader_init(&reader, &document);
                input[0] = (uint8_t)i;
                require(!s64_document_wire_reader_write(input, 1u, &reader),
                    "non-8TML unsupported byte rejected");
            }
        }
        length = fixture("a\r\nb\r");
        s64_document_wire_reader_init(&reader, &document);
        require(s64_document_wire_reader_write(input, length, &reader), "text CRLF reads");
        require(s64_document_wire_reader_finish(&reader) == S64_DOCUMENT_OK, "text CRLF valid");
        save();
        length = fixture("a\nb\n");
        require(output_length == length && !memcmp(output, input, length), "text LF normalized");
        s64_document_init_kind(&document, &body, S64_DOCUMENT_KIND_8TML);
        require(s64_document_write_wire(&document, collect, 0) == S64_DOCUMENT_INVALID_METADATA,
            "non-header text still rejected as 8TML");
    }

#ifdef S64_REU_BUFFER
    /* Fail each transfer of a known-good source, including validation header
     * rescans and the streaming pass after validation has already succeeded.
     * Leave a partial block at the end of both passes. */
    const unsigned int fault_length = 2049u;
    length = fixture("---\n8tml: 1\n---\n");
    s64_document_wire_reader_init(&reader, &document);
    require(s64_document_wire_reader_write(input, length, &reader), "read fault header");
    for (i = length; i < fault_length; ++i) require(s64_buffer_insert(&body, 'x'), "read fault body");
    s64_buffer_find_byte(&body, 0u, 0u); /* Invalidate the character window. */
    load_calls = 0u;
    save();
    split = load_calls;
    require(split > 8u, "fault sweep includes streaming and validation");
    for (i = 1u; i <= split; ++i) {
        /* Reinitializing a descriptor deliberately resets the failed document. */
        s64_buffer_init(&body);
        body.gap_start = body.cursor = fault_length;
        s64_buffer_find_byte(&body, 0u, 0u);
        load_calls = 0u; fail_load = i;
        output_length = sink_calls = 0u;
        require(s64_document_write_wire(&document, collect, 0) != S64_DOCUMENT_OK,
            "every injected REU read failure rejects serialization");
        require(s64_buffer_read_error(&body), "serialization retains REU fault");
        if (i == 5u) /* Last partial block of the 512-byte preflight. */
            require(!sink_calls && !output_length, "preflight failure reaches no sink");
        require(output_length < fault_length, "failed source never completes output");
        fail_load = 0u;
        require(s64_document_write_wire(&document, collect, 0) != S64_DOCUMENT_OK,
            "successful transport retry cannot authorize a faulted document");
    }
#endif
#ifdef __CC65__
    cprintf("8TML native tests passed\r\nX EXIT");
    while (cgetc() != 'x') {}
#else
    puts("8TML document tests passed");
#endif
    return 0;
}
