#!/usr/bin/env python3
"""Measure production Editor REU I/O scaling on the host, not C64 latency.

This builds the production editor/buffer/history/clipboard/formatting code
with a simulated two-bank REU.
Counters exclude fixture preparation, UI, overlays, disk and network. Host CPU
time is reported separately and is not a proxy for C64 responsiveness.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "client/build/editor-audit"
HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "editor.h"
#include "editor_internal.h"
#include "clipboard.h"
#include "document.h"
#include "platform/reu.h"

static unsigned char memory[2][65536];
static unsigned long loads, stores, loaded, stored;
static S64Editor editor;
static S64Clipboard clipboard;
static S64Document document;
static unsigned int output_bytes;

static uint8_t count_output(const uint8_t* data, uint16_t length, void* context)
{
    (void)context;
    assert(memcmp(memory[0] + output_bytes, data, length) == 0);
    output_bytes += length;
    return 1;
}

uint8_t s64_reu_probe(void) { return 1; }
uint16_t s64_reu_probe_banks(void) { return 2; }
uint8_t s64_reu_load(uint8_t bank, uint16_t address, void* target, uint16_t length)
{
    assert(bank < 2 && (unsigned long)address + length <= 65536ul);
    ++loads; loaded += length;
    memcpy(target, memory[bank] + address, length);
    return 1;
}
uint8_t s64_reu_store(uint8_t bank, uint16_t address, const void* source, uint16_t length)
{
    assert(bank < 2 && (unsigned long)address + length <= 65536ul);
    ++stores; stored += length;
    memcpy(memory[bank] + address, source, length);
    return 1;
}

static void fixture(unsigned int size, unsigned int lines)
{
    unsigned int i;
    memset(memory, 0, sizeof(memory));
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    for (i = 0; i < size; ++i)
        memory[0][i] = lines && i % 40u == 39u ? '\n' : 'a';
    editor.buffer.gap_start = size;
    editor.buffer.gap_end = S64_BUFFER_CAPACITY;
    editor.buffer.cursor = size / 2u;
    s64_editor_document_loaded(&editor);
    s64_editor_recalculate_position(&editor);
    s64_editor_ensure_cursor_visible(&editor);
    /* Every measurement begins at the midpoint with normal position caches. */
    assert(s64_buffer_cursor(&editor.buffer) == size / 2u);
}

static void check_backward_jump(unsigned int expected)
{
    assert(s64_buffer_cursor(&editor.buffer) == 30000u);
    loads = stores = loaded = stored = 0;
    assert(s64_editor_go_to_line(&editor, 2u));
    assert(s64_buffer_cursor(&editor.buffer) == expected);
    assert(editor.line == 2u && editor.column == 1u);
    assert(editor.position_cursor == expected);
    assert(loaded < 2048u);
}

static void backward_jump_to_second_line(void)
{
    fixture(60000u, 1u);
    check_backward_jump(40u);

    /* Uneven fixture: one long first line, then newlines at 29995, 29997
     * and 29999; line 2 is the single byte at offset 29996. */
    memset(memory[0], 'a', 60000u);
    memory[0][29995u] = '\n';
    memory[0][29997u] = '\n';
    memory[0][29999u] = '\n';
    s64_buffer_init(&editor.buffer);      /* Invalidate the read window. */
    editor.buffer.gap_start = 60000u;
    editor.buffer.cursor = 30000u;
    s64_editor_document_loaded(&editor);  /* Recalculate the position caches. */
    check_backward_jump(29996u);
}

int main(void)
{
    static const unsigned int sizes[] = {1024u, 16384u, 60000u};
    static const char* names[] = {
        "insert_midpoint", "backspace_midpoint", "move_right_midpoint",
        "end_of_line_midpoint", "goto_last_line", "copy_all",
        "paste_64_midpoint", "undo_insert_midpoint", "paste_256_midpoint",
        "undo_paste_256_midpoint", "paste_1024_midpoint", "save_preflight_and_write",
        "point_one_row_back", "overwrite_midpoint", "move_up_midpoint",
        "move_down_midpoint", "home_from_midpoint", "write_wire",
        "find_missing", "replace_all_sparse", "undo_replace_128", "find_previous_missing"
    };
    unsigned int n, lines, operation;
    /* One static host regression before the measured operations; the
     * reported rows and their counters stay unchanged. */
    backward_jump_to_second_line();
    for (n = 0; n < 3u; ++n) for (lines = 0; lines < 2u; ++lines)
    for (operation = 0; operation < sizeof(names) / sizeof(names[0]); ++operation) {
        unsigned int size = sizes[n];
        unsigned int before;
        unsigned int expected_matches = 0u, replacements = 0u, i;
        clock_t started;
        double seconds;
        int ok = 1;
        fixture(size, lines);
        if (operation == 5u) s64_editor_select_all(&editor);
        if (operation == 6u || operation == 8u || operation == 9u || operation == 10u) {
            clipboard.length = operation == 6u ? 64u : operation == 10u ? 1024u : 256u;
            memset(memory[1], 'p', clipboard.length);
        }
        if (operation == 9u) {
            assert(s64_editor_paste(&editor, &clipboard));
            s64_editor_mark_saved(&editor);
        }
        if (operation == 11u || operation == 17u) {
            static const char header[] = "---\n8tml: 1\n---\n";
            memcpy(memory[0], header, sizeof(header) - 1u);
            s64_buffer_init(&editor.buffer);
            editor.buffer.gap_start = size;
            s64_document_init(&document, &editor.buffer);
            output_bytes = 0u;
        }
        if (operation == 7u) {
            assert(s64_editor_insert(&editor, 'x'));
            s64_editor_mark_saved(&editor);
        }
        if (operation == 12u) assert(editor.view_cursor_row > 0u);
        if (operation == 13u) s64_editor_toggle_insert(&editor);
        if (operation == 20u) {
            char replacement[129];
            memset(replacement, 'p', sizeof(replacement) - 1u);
            replacement[sizeof(replacement) - 1u] = '\0';
            editor.selection_anchor = size / 2u - 128u;
            editor.selection_valid = 1u;
            assert(s64_editor_replace_selection(&editor, replacement));
        }
        if (operation == 19u) {
            for (i = 29u; i < size; i += 257u) {
                if (memory[0][i] == '\n') continue;
                memory[0][i] = 'X';
                ++expected_matches;
            }
            (void)s64_buffer_find_byte(&editor.buffer, size, 0u);
        }
        before = s64_buffer_length(&editor.buffer);
        loads = stores = loaded = stored = 0;
        started = clock();
        switch (operation) {
            case 0: ok = s64_editor_insert(&editor, 'x'); break;
            case 1: ok = s64_editor_backspace(&editor); break;
            case 2: s64_editor_right(&editor); break;
            case 3: s64_editor_end(&editor); break;
            case 4: ok = s64_editor_go_to_line(&editor, lines ? size / 40u + 1u : 1u); break;
            case 5: ok = s64_editor_copy(&editor, &clipboard); break;
            case 6: ok = s64_editor_paste(&editor, &clipboard); break;
            case 7: ok = s64_editor_undo(&editor); break;
            case 8: case 10: ok = s64_editor_paste(&editor, &clipboard); break;
            case 9: ok = s64_editor_undo(&editor); break;
            case 11:
                /* Measure a separate preflight for comparison with earlier builds. */
                ok = s64_document_check_source(&document) == S64_DOCUMENT_OK
                    && s64_document_write_wire(&document, count_output, 0) == S64_DOCUMENT_OK;
                break;
            case 12:
                ok = s64_editor_point(&editor, editor.view_cursor_row - 1u,
                    editor.view_cursor_column, 0u);
                break;
            case 13: ok = s64_editor_insert(&editor, 'x'); break;
            case 14: s64_editor_up(&editor); break;
            case 15: s64_editor_down(&editor); break;
            case 16: s64_editor_home(&editor); break;
            case 17: ok = s64_document_write_wire(&document, count_output, 0) == S64_DOCUMENT_OK; break;
            case 18: ok = !s64_editor_find_next(&editor, "missing", 1u); break;
            /* The harness lacks S64_MANAGED_OVERLAY, so s64_editor_replace_all
             * falls through to legacy; measure the shipping batched routine. */
            case 19: ok = s64_editor_replace_all_batched(&editor, "X", "YZ", &replacements) == S64_REPLACE_OK; break;
            case 20: ok = s64_editor_undo(&editor); break;
            case 21: ok = !s64_editor_find_previous(&editor, "missing", 1u); break;
        }
        seconds = (double)(clock() - started) / CLOCKS_PER_SEC;
        assert(ok);
        /* Validate each operation independently of its I/O counters. */
        if (operation == 0u) assert(s64_buffer_length(&editor.buffer) == before + 1u);
        if (operation == 1u || operation == 7u)
            assert(s64_buffer_length(&editor.buffer) == before - 1u);
        if (operation == 5u) assert(clipboard.length == size);
        if (operation == 6u) assert(s64_buffer_length(&editor.buffer) == before + 64u);
        if (operation == 8u) assert(s64_buffer_length(&editor.buffer) == before + 256u);
        if (operation == 9u) assert(s64_buffer_length(&editor.buffer) == before - 256u);
        if (operation == 10u) {
            assert(s64_buffer_length(&editor.buffer) == before + 1024u);
        }
        if (operation == 11u || operation == 17u) assert(output_bytes == size);
        if (operation == 12u)
            assert(s64_buffer_cursor(&editor.buffer) == size / 2u - 40u);
        if (operation == 13u) {
            assert(s64_buffer_length(&editor.buffer) == before);
            assert(s64_buffer_cursor(&editor.buffer) == size / 2u + 1u);
        }
        if (operation == 14u) assert(s64_buffer_cursor(&editor.buffer) == size / 2u - 40u);
        if (operation == 15u) assert(s64_buffer_cursor(&editor.buffer) == size / 2u + 40u);
        if (operation == 16u) assert(s64_buffer_cursor(&editor.buffer)
            == (lines ? size / 2u - size / 2u % 40u : 0u));
        if (operation == 18u || operation == 21u) {
            assert(s64_buffer_cursor(&editor.buffer) == size / 2u);
            /* Allow chunk overlap, but no second scan of the suffix. */
            assert(loaded <= size + size / 10u);
        }
        if (operation == 19u) {
            assert(replacements == expected_matches);
            assert(s64_buffer_length(&editor.buffer) == size + expected_matches);
        }
        if (operation == 20u) assert(s64_buffer_length(&editor.buffer) == before);
        printf("%u,%s,%s,%lu,%lu,%lu,%lu,%.9f\n", size,
            lines ? "lines_40_columns" : "single_long_line", names[operation],
            loads, stores, loaded, stored, seconds);
        if (operation == 10u)
            assert(!s64_editor_undo(&editor)); /* Existing history payload limit. */
        if (operation == 13u)
            assert(s64_buffer_char_at(&editor.buffer, size / 2u) == 'x');
    }
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc", help="Host C compiler")
    parser.add_argument("--output", type=Path, default=BUILD / "editor-io-scaling.json")
    args = parser.parse_args()
    production_sources = ["client/src/buffer_reu.c", "client/src/clipboard.c",
                          "client/src/history_reu.c", "client/src/editor.c",
                          "client/src/editor_format.c",
                          "client/src/document.c", "client/src/charset.c"]
    source_hashes = {}
    header_hashes = {}
    with TemporaryDirectory(prefix="see64you-editor-perf-") as scratch:
        work = Path(scratch)
        source = work / "editor-io-scaling.c"
        binary = work / ("editor-io-scaling.exe" if os.name == "nt" else "editor-io-scaling")
        source.write_text(HARNESS)
        private_sources = []
        inputs = [ROOT / name for name in production_sources]
        inputs.extend(sorted((ROOT / "client/src").rglob("*.h")))
        for file in inputs:
            name = file.relative_to(ROOT).as_posix()
            content = file.read_bytes()
            private = work / name
            private.parent.mkdir(parents=True, exist_ok=True)
            private.write_bytes(content)
            if file.suffix == ".c":
                source_hashes[name] = hashlib.sha256(content).hexdigest()
                private_sources.append(str(private))
            else:
                header_hashes[name] = hashlib.sha256(content).hexdigest()
        subprocess.run([args.cc, "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-DS64_REU_BUFFER=1", "-DS64_INDEPENDENT_EDITOR=1",
                        "-I", str(work / "client/src"), str(source),
                        *private_sources, "-o", str(binary)],
                       cwd=ROOT, check=True)
        result = subprocess.run([str(binary)], cwd=ROOT, text=True, capture_output=True,
                                check=True, timeout=120)
    rows = []
    for line in result.stdout.splitlines():
        size, fixture, operation, loads, stores, loaded, stored, seconds = line.split(",")
        rows.append(dict(size_bytes=int(size), fixture=fixture, operation=operation,
                         reu_load_calls=int(loads), reu_store_calls=int(stores),
                         reu_loaded_bytes=int(loaded), reu_stored_bytes=int(stored),
                         host_cpu_seconds=float(seconds)))
    assert len(rows) == 132
    report = {"measurement": "host REU I/O counters; not latency or C64 cycles",
              "scope": "production direct Editor functions; Replace All measures the shipping batched routine; excludes shipping overlay/UI",
              "fixture": "midpoint cursor, gap at EOF, word wrap on; setup and position caches excluded",
              "save_scope": "write_wire includes source validation and serialization; save_preflight_and_write adds the former separate preflight. Both exclude DOS and UI",
              "history_limit": "256-byte paste can be undone; 1024-byte paste clears history by existing contract",
              "host_abi": "metadata sizes follow the host ABI and differ from cc65",
              "timing": "host process CPU time for one operation; resolution CLOCKS_PER_SEC; not C64 latency",
              "production_source_sha256": source_hashes,
              "production_header_sha256": header_hashes,
              "rows": rows}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(report["measurement"])
    print("bytes fixture operation load_calls store_calls loaded_bytes stored_bytes host_cpu_seconds")
    for row in rows:
        print(" ".join(str(value) for value in row.values()))
    print("Report:", args.output)


if __name__ == "__main__":
    main()
