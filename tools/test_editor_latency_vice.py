#!/usr/bin/env python3
"""Measure direct production Editor operations in VICE using emulated jiffies.

This excludes the shipping overlay, redraw and physical keyboard. Zero ticks
means below clock resolution, not zero latency. Warp changes host run duration,
not the emulated clock. ROMs remain external and are never copied into reports.
"""
import argparse
from contextlib import suppress
import hashlib
import json
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "client/build/editor-audit/latency-vice"
sys.path.insert(0, str(ROOT / "tools/vice"))
from test_reu_probe import wait_for_monitor

NAMES = ("insert_midpoint", "backspace_midpoint", "move_right_midpoint",
         "end_of_line_midpoint", "goto_last_line", "copy_all",
         "paste_64_midpoint", "undo_insert_midpoint", "move_up_midpoint",
         "move_down_midpoint", "home_from_midpoint", "save_preflight_and_write", "write_wire",
         "read_wire", "replace_all_sparse", "page_up", "page_down", "goto_line_backwards", "find_previous_miss", "word_right")
SOURCE = r'''
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "editor.h"
#include "editor_internal.h"
#include "clipboard.h"
#include "document.h"
#include "platform/reu.h"
#define MAIL ((volatile unsigned char*)0xc040)
#ifndef FIRST_OPERATION
#define FIRST_OPERATION 0u
#endif
static S64Editor editor;
static S64Clipboard clipboard;
static S64Document document;
static S64DocumentWireReader reader;
static unsigned char chunk[64];
static unsigned char input_pattern[320]; /* Five 64-byte reads with 40-column lines. */
static const unsigned int sizes[3] = {1024u,16384u,60000u};
static const unsigned char source_header[] = "---\n8tml: 1\n---\n";
/* Wire source uses ASCII even when compiling this probe for PETSCII. */
static const unsigned char wire_header[] = {45,45,45,10,56,116,109,108,58,32,49,10,45,45,45,10};
static unsigned int n, lines, operation, size, offset, count, i, before;
static unsigned int output_bytes, expected_matches, replacements;
static unsigned char index;
static int ok;
static clock_t started, elapsed;
static void word(unsigned char at, unsigned int value)
{ MAIL[at] = (unsigned char)value; MAIL[at+1] = (unsigned char)(value>>8); }
static void longword(unsigned char at, unsigned long value)
{ word(at,(unsigned int)value); word(at+2,(unsigned int)(value>>16)); }
static void failure(unsigned char code)
{ MAIL[1]=index; MAIL[2]=code; MAIL[0]=0x5a; for (;;) {} }
#ifdef S64_NATIVE_WORD_SCAN
unsigned char __fastcall__ s64_editor_word_scan(unsigned int packed);
unsigned char __fastcall__ s64_wrap_width(const unsigned char* row, unsigned char count);

static void check_word_scan(void)
{
    unsigned int byte;
    unsigned char mode;
    unsigned char word;
    const unsigned int block = sizeof(s64_editor_scan) - 1u;
    unsigned int actual;
    unsigned char expected;

    for (byte = 0; byte < 256u; ++byte) {
        word = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z')
            || (byte >= '0' && byte <= '9') || byte == '_';
        s64_editor_scan[0] = (unsigned char)byte;
        for (mode = 0; mode < 4u; ++mode) {
            actual = s64_editor_word_scan(((unsigned int)mode << 8) | 1u);
            expected = ((mode & 1u) == word) ^ (mode >> 1);
            if (actual != expected) {
                MAIL[3] = (unsigned char)byte;
                MAIL[4] = mode;
                MAIL[5] = actual;
                MAIL[6] = expected;
                failure(25);
            }
        }
    }
    s64_editor_scan[0] = 'A';
    s64_editor_scan[1] = '.';
    s64_editor_scan[2] = '9';
    s64_editor_scan[3] = '_';
    if (s64_editor_word_scan(0x0104u) != 1u || s64_editor_word_scan(0x0304u) != 2u) {
        failure(26);
    }
    memset(s64_editor_scan, 'a', sizeof(s64_editor_scan));
    s64_editor_scan[126] = 'Z';
    s64_editor_scan[127] = '9';
    s64_editor_scan[128] = '_';
    if (s64_editor_word_scan(0x0100u | block) != block) {
        failure(28);
    }
    s64_editor_scan[block - 1u] = '.';
    if (s64_editor_word_scan(0x0100u | block) != block - 1u) {
        failure(29);
    }
    s64_editor_scan[127] = 'a';
    s64_editor_scan[128] = 'a';
    s64_editor_scan[block - 1u] = 'a';
    if (s64_editor_word_scan(0x0100u | block) != block || s64_editor_scan[block] != 0u) {
        failure(30);
    }
    s64_editor_scan[1] = '.';
    if (s64_editor_word_scan(0x0100u | block) != 1u) {
        failure(31);
    }
    s64_editor_scan[1] = 'B';
    s64_editor_scan[2] = '.';
    if (s64_editor_word_scan(0x0100u | block) != 2u) {
        failure(32);
    }
    s64_editor_scan[2] = 'a';
    s64_editor_scan[3] = '.';
    if (s64_editor_word_scan(0x0100u | block) != 3u) {
        failure(33);
    }
    memset(s64_editor_scan, 'a', block);
    if (s64_editor_word_scan(0x0300u | block) != 0u) {
        failure(34);
    }
    s64_editor_scan[0] = '.';
    if (s64_editor_word_scan(0x0300u | block) != 1u) {
        failure(35);
    }
    s64_editor_scan[block - 1u] = '.';
    if (s64_editor_word_scan(0x0300u | block) != block) {
        failure(36);
    }

    for (byte = 0; byte < block; ++byte) {
        s64_editor_scan[byte] = byte & 1u ? 'Z' : 'a';
    }
    if (s64_editor_word_scan(0x0100u | block) != block
        || s64_editor_word_scan(0x0100u | (block - 1u)) != block - 1u) {
        failure(40);
    }
    s64_editor_scan[block - 1u] = 'Z';
    for (byte = 6u; byte < 12u; ++byte) {
        s64_editor_scan[byte] = '.';
        if (s64_editor_word_scan(0x0100u | block) != byte) failure(41);
        s64_editor_scan[byte] = byte & 1u ? 'Z' : 'a';
    }
    s64_editor_scan[4] = '9';
    s64_editor_scan[5] = '_';
    s64_editor_scan[6] = 'b';
    s64_editor_scan[7] = '.';
    if (s64_editor_word_scan(0x0100u | block) != 7u) failure(42);
}

static void check_word_left(void)
{
    unsigned char block;

    s64_editor_init(&editor);
    memset(chunk, 'a', sizeof(chunk));
    chunk[0] = '.';
    for (block = 0; block < 8u; ++block) {
        if (block == 7u) chunk[sizeof(chunk) - 1u] = '.';
        if (!s64_buffer_append(&editor.buffer, chunk, sizeof(chunk))) failure(37);
        chunk[0] = 'a';
    }
    s64_editor_document_loaded(&editor);
    s64_editor_word_left(&editor);
    if (s64_buffer_cursor(&editor.buffer) != 1u || editor.column != 2u) failure(38);
    s64_editor_word_left(&editor);
    if (s64_buffer_cursor(&editor.buffer) != 0u || editor.column != 1u) failure(39);
}

static void check_wrap_scan(void)
{
    unsigned char count, width, expected, mark, pos;
    unsigned char row[41];

    for (mark = 0; mark < sizeof(row); ++mark) {
        memset(row, 'a', sizeof(row));
        row[mark] = ' ';
        row[(mark + 13u) % sizeof(row)] = '\n';
        for (count = 0; count <= sizeof(row); ++count) {
            width = count > 40u ? 40u : count;
            expected = 0u;
            for (pos = 0u; pos < width && row[pos] != '\n'; ++pos) {
                if (row[pos] == ' ') expected = pos + 1u;
            }
            if (pos < width || count == width || row[width] == ' '
                || row[width] == '\n' || expected == 0u) expected = pos;
            if (s64_wrap_width(row, count) != expected) {
                MAIL[3] = mark;
                MAIL[4] = count;
                MAIL[5] = expected;
                failure(27);
            }
        }
    }
}
#endif
static uint8_t count_output(const uint8_t* data, uint16_t length, void* context)
{
    (void)data;
    (void)context;
    output_bytes += length;
    return 1u;
}
static uint8_t read_source(void)
{
    unsigned int pattern_offset = 0u;

    s64_document_wire_reader_init(&reader,&document);
    if(!s64_document_wire_reader_write(wire_header,sizeof(wire_header),&reader)) return 0u;
    for(offset=sizeof(wire_header); offset<size; offset+=count) {
        count=size-offset;
        if(count>64u) count=64u;
        if(!s64_document_wire_reader_write(input_pattern+pattern_offset,count,&reader)) return 0u;
        pattern_offset+=64u;
        if(pattern_offset==sizeof(input_pattern)) pattern_offset=0u;
    }
    return s64_document_wire_reader_finish(&reader)==S64_DOCUMENT_OK;
}
static void fixture(void)
{
    s64_editor_init(&editor);
    s64_clipboard_init(&clipboard);
    expected_matches=0u;
    for (offset=0; offset<size; offset+=count) {
        count=size-offset; if(count>64u) count=64u;
        for(i=0;i<count;++i) {
            chunk[i]=lines && (offset+i)%40u==39u ? '\n' : 'a';
            if(operation==14u && chunk[i]!='\n' && (offset+i)%257u==29u) {
                chunk[i]='X';
                ++expected_matches;
            }
        }
        if(!s64_reu_store(0,(uint16_t)offset,chunk,(uint16_t)count)) failure(1);
    }
    editor.buffer.gap_start=size;
    editor.buffer.gap_end=S64_BUFFER_CAPACITY;
    editor.buffer.cursor=size/2u;
    s64_editor_document_loaded(&editor);
    s64_editor_recalculate_position(&editor);
    s64_editor_ensure_cursor_visible(&editor);
}
int main(void)
{
    MAIL[0]=1; index=0;
    /* Unwrapped Down must clamp before a 16-bit column addition overflows. */
    size=40000u; lines=0; operation=0;
    fixture();
    editor.buffer.cursor=size;
    if(!s64_buffer_append(&editor.buffer,(const unsigned char*)"\nx",2u)) failure(62);
    editor.buffer.cursor=size;
    s64_editor_document_loaded(&editor);
    editor.word_wrap=0;
    s64_editor_recalculate_position(&editor);
    s64_editor_down(&editor);
    if(s64_buffer_cursor(&editor.buffer)!=size+2u) failure(60);
    s64_editor_up(&editor);
    if(s64_buffer_cursor(&editor.buffer)!=40000u) failure(61);
#ifdef S64_NATIVE_WORD_SCAN
    check_word_scan();
    check_word_left();
    check_wrap_scan();
#endif
    for(n=0;n<3u;++n) for(lines=0;lines<2u;++lines)
    for(operation=FIRST_OPERATION;operation<FIRST_OPERATION+OPERATION_COUNT;++operation) {
        size=sizes[n];
        if(operation==13u) {
            s64_buffer_init(&editor.buffer);
            s64_document_init(&document,&editor.buffer);
            for(i=0u;i<sizeof(input_pattern);++i) input_pattern[i]=lines && i%40u==39u ? 10u : 97u;
        } else fixture();
        if(operation==5u) s64_editor_select_all(&editor);
        if(operation==6u) {
            memset(chunk,'p',64u);
            if(!s64_reu_store(1,0,chunk,64u)) failure(2);
            clipboard.length=64u;
        }
        if(operation==7u) {
            if(!s64_editor_insert(&editor,'x')) failure(3);
            s64_editor_mark_saved(&editor);
        }
        if(operation==11u || operation==12u) {
            if(!s64_reu_store(0,0,source_header,sizeof(source_header)-1u)) failure(9);
            s64_buffer_init(&editor.buffer);
            editor.buffer.gap_start=size;
            s64_document_init(&document,&editor.buffer);
            output_bytes=0u;
        }
        before=s64_buffer_length(&editor.buffer);
        ok=1; started=clock();
        switch(operation) {
            case 0: ok=s64_editor_insert(&editor,'x'); break;
            case 1: ok=s64_editor_backspace(&editor); break;
            case 2: s64_editor_right(&editor); break;
            case 3: s64_editor_end(&editor); break;
            case 4: ok=s64_editor_go_to_line(&editor,lines ? size/40u+1u : 1u); break;
            case 5: ok=s64_editor_copy(&editor,&clipboard); break;
            case 6: ok=s64_editor_paste(&editor,&clipboard); break;
            case 7: ok=s64_editor_undo(&editor); break;
            case 8: s64_editor_up(&editor); break;
            case 9: s64_editor_down(&editor); break;
            case 10: s64_editor_home(&editor); break;
            case 11:
                ok=s64_document_check_source(&document)==S64_DOCUMENT_OK
                    && s64_document_write_wire(&document,count_output,0)==S64_DOCUMENT_OK;
                break;
            case 12: ok=s64_document_write_wire(&document,count_output,0)==S64_DOCUMENT_OK; break;
            case 13: ok=read_source(); break;
            /* The harness lacks S64_MANAGED_OVERLAY, so s64_editor_replace_all
             * falls through to legacy; measure the shipping batched routine. */
            case 14: ok=s64_editor_replace_all_batched(&editor,"X","YZ",&replacements) == S64_REPLACE_OK; break;
            case 15: s64_editor_page_up(&editor); break;
            case 16: s64_editor_page_down(&editor); break;
            case 17: ok=s64_editor_go_to_line(&editor,lines ? 2u : 1u); break;
            case 18: ok=!s64_editor_find_previous(&editor,"missing",0u); break;
            case 19: s64_editor_word_right(&editor); break;
        }
        elapsed=clock()-started;
        if(!ok) failure(4);
        if(operation==0u && s64_buffer_length(&editor.buffer)!=before+1u) failure(5);
        if((operation==1u || operation==7u) && s64_buffer_length(&editor.buffer)!=before-1u) failure(6);
        if(operation==5u && clipboard.length!=size) failure(7);
        if(operation==6u && s64_buffer_length(&editor.buffer)!=before+64u) failure(8);
        if(operation==8u && s64_buffer_cursor(&editor.buffer)!=size/2u-40u) failure(10);
        if(operation==9u && s64_buffer_cursor(&editor.buffer)!=size/2u+40u) failure(11);
        if(operation==10u && s64_buffer_cursor(&editor.buffer)!=(lines ? size/2u-size/2u%40u : 0u)) failure(12);
        if((operation==11u || operation==12u) && output_bytes!=size) failure(13);
        if(operation==13u && s64_buffer_length(&editor.buffer)!=size) failure(14);
        if(operation==14u && (replacements!=expected_matches
            || s64_buffer_length(&editor.buffer)!=before+expected_matches)) failure(15);
        if(operation==15u && size>1024u && s64_buffer_cursor(&editor.buffer)!=size/2u-880u) failure(16);
        if(operation==16u && size>1024u && s64_buffer_cursor(&editor.buffer)!=size/2u+880u) failure(17);
        if(operation==17u && s64_buffer_cursor(&editor.buffer)!=(lines ? 40u : 0u)) failure(18);
        if(operation==18u && s64_buffer_cursor(&editor.buffer)!=size/2u) failure(19);
        if(operation==19u && !lines && s64_buffer_cursor(&editor.buffer)!=size) failure(20);
        MAIL[1]=index; word(2,size); longword(4,(unsigned long)elapsed);
        longword(8,(unsigned long)CLOCKS_PER_SEC);
        MAIL[12]=(unsigned char)lines; MAIL[13]=(unsigned char)operation;
        word(14,s64_buffer_length(&editor.buffer));
        MAIL[0]=0xa5;
        while(MAIL[0]==0xa5) {}
        ++index; MAIL[0]=1;
    }
    MAIL[0]=0xff;
    for(;;) {}
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=BUILD / "latency.json")
    parser.add_argument("--operation", choices=NAMES, help="Measure one operation across all fixtures")
    parser.add_argument("--case-timeout", type=float, default=180)
    args = parser.parse_args()
    if args.case_timeout <= 0:
        parser.error("--case-timeout must be positive")
    operation_flags = [f"-DOPERATION_COUNT={len(NAMES)}"]
    if args.operation is not None:
        operation_flags = [f"-DFIRST_OPERATION={NAMES.index(args.operation)}", "-DOPERATION_COUNT=1"]
    BUILD.mkdir(parents=True, exist_ok=True)
    roms = []
    for name in ("kernal", "basic", "chargen"):
        path = args.rom_dir.resolve() / (name + ".rom")
        if not path.is_file():
            raise FileNotFoundError(path)
        roms += ["-" + name, str(path)]
    source = BUILD / "latency.c"
    source.write_text(SOURCE)
    sources = [source, ROOT / "client/src/buffer_reu.c", ROOT / "client/src/editor.c",
               ROOT / "client/src/editor_format.c", ROOT / "client/src/clipboard.c",
               ROOT / "client/src/history_reu.c",
               ROOT / "client/src/document.c", ROOT / "client/src/charset.c",
               ROOT / "client/src/platform/reu.c", ROOT / "client/src/platform/reu_dma.s",
               ROOT / "client/src/editor_word_scan.s", ROOT / "client/src/editor_wrap_scan.s"]
    objects = []
    source_hashes = {}
    private_sources = BUILD / "sources"
    for header in sorted((ROOT / "client/src").rglob("*.h")):
        relative = header.relative_to(ROOT)
        private = private_sources / relative
        private.parent.mkdir(parents=True, exist_ok=True)
        content = header.read_bytes()
        private.write_bytes(content)
        source_hashes[relative.as_posix()] = hashlib.sha256(content).hexdigest()
    for item in sources:
        # cl65 may create an intermediate .s next to its input even with -o.
        # Private copies prevent collisions with a concurrent shipping build.
        private = private_sources / item.relative_to(ROOT)
        private.parent.mkdir(parents=True, exist_ok=True)
        content = item.read_bytes()
        private.write_bytes(content)
        if item != source:
            source_hashes[item.relative_to(ROOT).as_posix()] = hashlib.sha256(content).hexdigest()
        obj = BUILD / (item.stem + ".o")
        subprocess.run(["cl65", "-t", "c64", "-Os", "-DS64_REU_BUFFER=1",
                        "-DS64_INDEPENDENT_EDITOR=1", "-DS64_NATIVE_PETSCII=1", "-DS64_NATIVE_WORD_SCAN=1",
                        *operation_flags,
                        "-I" + str(private_sources / "client/src"), "-c", "-o", str(obj), str(private)],
                       cwd=ROOT, check=True, timeout=60)
        objects.append(str(obj))
    prg = BUILD / "LATENCY.PRG"
    subprocess.run(["cl65", "-t", "c64", "-Wl", "-D,__STACKSIZE__=0x0400",
                    "-m", str(BUILD / "latency.map"), "-o", str(prg), *objects],
                   cwd=ROOT, check=True, timeout=60)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    command = ["xvfb-run", "-a", "x64sc", "+sound", "-warp", "-pal", "-reu", "-reusize", "16384",
               "-autostartprgmode", "1", "-binarymonitor",
               "-binarymonitoraddress", f"ip4://127.0.0.1:{port}", *roms,
               "-autostart", str(prg)]
    rows = []
    monitor = None
    with (BUILD / "vice.log").open("w") as log:
        process = subprocess.Popen(command, stdout=log, stderr=log)
        try:
            monitor = wait_for_monitor("127.0.0.1", port, 20)
            for index in range(6 * (1 if args.operation is not None else len(NAMES))):
                deadline = time.monotonic() + args.case_timeout
                while True:
                    data = monitor.read_memory(0xc040, 0xc04f)
                    if data[0] == 0x5a:
                        raise AssertionError(f"Diagnostic failure case={data[1]} code={data[2]} data={data[3:].hex()}")
                    if data[0] == 0xa5:
                        break
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise TimeoutError(f"VICE case {index}: mailbox {data.hex()}; see {BUILD / 'vice.log'}")
                    monitor.resume()
                    time.sleep(.05)
                assert data[1] == index, (index, data.hex())
                size, ticks, rate = struct.unpack_from("<HII", data, 2)
                assert rate > 0 and data[12] in (0, 1) and data[13] < len(NAMES)
                row = dict(size_bytes=size,
                           fixture="lines_40_columns" if data[12] else "single_long_line",
                           operation=NAMES[data[13]], ticks=ticks, clocks_per_second=rate,
                           emulated_seconds=ticks / rate,
                           below_clock_resolution=ticks == 0)
                rows.append(row)
                print(json.dumps(row), flush=True)
                monitor.write_memory(0xc040, b"\x00")
                monitor.resume()
        finally:
            if monitor is not None:
                with suppress(Exception):
                    monitor.quit()
                with suppress(Exception):
                    monitor.close()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
    report = {"measurement": "VICE C64 emulated clock() jiffies; zero means below resolution",
              "scope": "production direct Editor functions; Replace All measures the shipping batched routine; excludes shipping overlay/UI and physical input",
              "fixture": "midpoint cursor, gap at EOF, word wrap on; setup excluded",
              "program_sha256": hashlib.sha256(prg.read_bytes()).hexdigest(),
              "fixture_source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
              "production_source_sha256": source_hashes,
              "vice_mode": "16 MiB REU, warp enabled, PAL C64 machine timing",
              "compiler": subprocess.check_output(["cl65", "--version"], stderr=subprocess.STDOUT, text=True).strip(),
              "rows": rows}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print("Report:", args.output)


if __name__ == "__main__":
    main()
