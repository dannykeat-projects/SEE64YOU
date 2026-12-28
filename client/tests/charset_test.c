#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "charset.h"

static void test_printable_ascii_round_trip(void)
{
    uint16_t value;

    for (value = 0x20u; value <= 0x7Eu; ++value) {
        uint8_t petscii = 0u;
        uint8_t ascii = 0u;

        assert(s64_charset_ascii_to_petscii((uint8_t)value, &petscii));
        assert(s64_charset_petscii_to_ascii(petscii, &ascii));
        assert(ascii == (uint8_t)value);
    }
}

static void test_letter_ranges(void)
{
    uint8_t value;

    assert(s64_charset_ascii_to_petscii(0x41u, &value) && value == 0xC1u);
    assert(s64_charset_ascii_to_petscii(0x5Au, &value) && value == 0xDAu);
    assert(s64_charset_ascii_to_petscii(0x61u, &value) && value == 0x41u);
    assert(s64_charset_ascii_to_petscii(0x7Au, &value) && value == 0x5Au);

    assert(s64_charset_petscii_to_ascii(0xC1u, &value) && value == 0x41u);
    assert(s64_charset_petscii_to_ascii(0xDAu, &value) && value == 0x5Au);
    assert(s64_charset_petscii_to_ascii(0x41u, &value) && value == 0x61u);
    assert(s64_charset_petscii_to_ascii(0x5Au, &value) && value == 0x7Au);
}

static void test_shifted_punctuation(void)
{
    static const uint8_t ascii_values[] = {
        0x5Cu, 0x5Fu, 0x60u, 0x7Bu, 0x7Cu, 0x7Du, 0x7Eu
    };
    static const uint8_t petscii_values[] = {
        0xBFu, 0xA4u, 0xADu, 0xB3u, 0xDDu, 0xABu, 0xB1u
    };
    uint8_t i;

    for (i = 0u; i < sizeof(ascii_values); ++i) {
        uint8_t value = 0u;

        assert(s64_charset_ascii_to_petscii(ascii_values[i], &value));
        assert(value == petscii_values[i]);
        assert(s64_charset_petscii_to_ascii(petscii_values[i], &value));
        assert(value == ascii_values[i]);
    }
}

static void test_newline_and_rejections(void)
{
    uint8_t value = 0u;

    assert(s64_charset_ascii_to_petscii(0x0Au, &value) && value == 0x0Du);
    assert(s64_charset_petscii_to_ascii(0x0Du, &value) && value == 0x0Au);
    assert(!s64_charset_petscii_to_ascii(0x5Cu, &value));
    assert(!s64_charset_petscii_to_ascii(0x5Fu, &value));
    assert(!s64_charset_petscii_to_ascii(0x60u, &value));
    assert(!s64_charset_petscii_to_ascii(0x7Fu, &value));
    assert(!s64_charset_ascii_to_petscii(0x80u, &value));
}

static void test_full_decode_and_source_filter(void)
{
    uint8_t inverse[256];
    uint16_t value;

    for (value = 0u; value < 256u; ++value) inverse[value] = 0xFFu;
    for (value = 0u; value < 128u; ++value) {
        uint8_t petscii;
        if (s64_charset_ascii_to_petscii((uint8_t)value, &petscii)) {
            assert(inverse[petscii] == 0xFFu);
            inverse[petscii] = (uint8_t)value;
        }
    }
    for (value = 0u; value < 256u; ++value) {
        uint8_t decoded;
        uint8_t block = (uint8_t)value;
        uint8_t ascii = (uint8_t)value;
        uint8_t ascii_allowed = ascii == 9u || ascii == 10u || (ascii >= 32u && ascii <= 126u);
        uint8_t expected_native;
#ifdef S64_NATIVE_PETSCII
        uint8_t wire = inverse[value];
#else
        uint8_t wire = (uint8_t)value;
#endif
        uint8_t allowed = wire == 9u || wire == 10u || (wire >= 32u && wire <= 126u);

        assert(s64_charset_petscii_to_ascii((uint8_t)value, &decoded) == (inverse[value] != 0xFFu));
        if (inverse[value] != 0xFFu) assert(decoded == inverse[value]);
        assert(s64_charset_source_to_ascii(&block, 1u) == allowed);
        if (allowed) assert(block == wire);
        assert(s64_charset_source_from_ascii(&ascii, 1u) == ascii_allowed);
        if (ascii_allowed) {
            assert(s64_charset_ascii_to_native((uint8_t)value, &expected_native));
            assert(ascii == expected_native);
        }
    }
}

/* Compare blocks with the exhaustive single-byte cases above. Only the
 * prefix before the first invalid byte may change. */
static void check_source_blocks(uint8_t (*convert)(uint8_t*, uint8_t))
{
    uint8_t block[8];
    uint8_t expected[8];
    uint16_t value;
    uint8_t position, i;

    block[0] = 0x41u;
    assert(convert(block, 0u) && block[0] == 0x41u);
    for (value = 0u; value < 256u; ++value) {
        for (position = 0u; position < sizeof(block); ++position) {
            uint8_t valid = 1u;
            for (i = 0u; i < sizeof(block); ++i) {
                block[i] = expected[i] = i == position ? (uint8_t)value : 0x41u;
                if (valid) valid = convert(&expected[i], 1u);
            }
            assert(convert(block, sizeof(block)) == valid);
            for (i = 0u; i < sizeof(block); ++i) assert(block[i] == expected[i]);
        }
    }
}

/* A full DOS block crosses two 8-bit counter boundaries. */
static void check_source_valid_spans(void)
{
    static const uint16_t positions[] = { 0u, 63u, 254u, 255u, 509u, 510u, 511u };
    uint8_t block[512];
    uint16_t value, i;
    uint8_t position;

    for (i = 0u; i < sizeof(block); ++i) block[i] = 0x41u;
    assert(s64_charset_source_valid(block, 0u));
    for (value = 0u; value < 256u; ++value) {
        uint8_t probe = (uint8_t)value;
        uint8_t valid = s64_charset_source_to_ascii(&probe, 1u);
        for (position = 0u; position < sizeof(positions) / sizeof(positions[0]); ++position) {
            i = positions[position];
            block[i] = (uint8_t)value;
            assert(s64_charset_source_valid(block, sizeof(block)) == valid);
            assert(block[i] == value);
            block[i] = 0x41u;
        }
    }
    for (i = 0u; i < sizeof(block); ++i) assert(block[i] == 0x41u);
}

int main(void)
{
    test_printable_ascii_round_trip();
    test_letter_ranges();
    test_shifted_punctuation();
    test_newline_and_rejections();
    test_full_decode_and_source_filter();
    check_source_blocks(s64_charset_source_to_ascii);
    check_source_blocks(s64_charset_source_from_ascii);
    check_source_valid_spans();
    puts("charset tests passed");
    return 0;
}
