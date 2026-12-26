#!/usr/bin/env python3
"""VICE diagnostic of production REU Editor, UI, menu and clipboard functions.

Uses a small diagnostic driver, not the shipping launcher/overlay lifecycle.
Large fixtures are written through REU setup, never by monitor-editing state.
Prompt input uses the KERNAL keyboard buffer; physical keyboard is untested.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from test_independent_programs_vice import screen, key
from test_independent_programs_vice import wait_for_monitor

HARNESS = r'''
#include <conio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "editor.h"
#include "ui.h"
#include "menu.h"
#include "platform/reu.h"
#define STAGE (*(volatile unsigned char*)0xcf40)
#define ACK (*(volatile unsigned char*)0xcf41)
#define FAIL (*(volatile unsigned char*)0xcf42)
#define VISUAL (*(volatile unsigned char*)0xcf43)
#define MAIL_READY (*(volatile unsigned int*)0xcf58)
static S64Editor editor;
static S64Clipboard clipboard;
static S64Document document;
static unsigned char chunk[64];
static unsigned char checked[64];
static unsigned int length;
static void require(unsigned char ok, unsigned char detail) {
    if (!ok) { FAIL=detail; for (;;) {} }
}
static void checkpoint(unsigned char stage) {
    STAGE=stage; while (ACK!=stage) {} VISUAL=0;
}
static unsigned char fixture_byte(unsigned int offset) {
    return offset%40u==39u ? '\n' : (unsigned char)(0x41u+offset%26u);
}
static void exact(unsigned char detail) {
    unsigned int at, i, count;
    require(s64_buffer_length(&editor.buffer)==length,detail);
    for (at=0;at<length;at+=count) {
        count=length-at; if (count>64u) count=64u;
        require(s64_buffer_read(&editor.buffer,at,checked,count)==count,detail);
        for (i=0;i<count;++i) require(checked[i]==fixture_byte(at+i),detail);
    }
}
static void fixture(unsigned int size) {
    unsigned int at,i,count;
    s64_editor_init(&editor); s64_clipboard_init(&clipboard);
    length=size;
    for (at=0;at<size;at+=count) {
        count=size-at; if (count>64u) count=64u;
        for (i=0;i<count;++i) chunk[i]=fixture_byte(at+i);
        require(s64_reu_store(0u,at,chunk,count),1);
    }
    editor.buffer.gap_start=size;
    editor.buffer.gap_end=S64_BUFFER_CAPACITY;
    editor.buffer.cursor=0u;
    s64_editor_document_loaded(&editor);
    s64_ui_init(0); s64_ui_render(&editor);
    exact(2);
}
static void blank_tail(unsigned char first) {
    unsigned int at;
    for(at=(unsigned int)first*40u;at<960u;++at)
        if ((*(volatile unsigned char*)(0x0400u+at)&127u)!=32u) VISUAL=1;
}
void __fastcall__ s64_ui_body_row_fast(const unsigned char* cells);

static void compare_body_painter(void) {
    static unsigned char reference[40];
    unsigned int value;
    unsigned char column, used = 0;
    volatile const unsigned char* colour = (volatile const unsigned char*)0xd878u;

    textcolor(COLOR_GREEN);
    revers(0);
    /* Compare every byte the row painter can be given. CR and LF are
       delimiters and never reach the painted row. */
    for (value=1u; value<256u; ++value) {
        if (value==10u || value==13u) continue;
        chunk[used++]=(unsigned char)value;
        if (used<40u && value<255u) continue;
        memset(chunk+used,' ',40u-used);
        gotoxy(0,3);
        for (column=0; column<40u; ++column) cputc(chunk[column]);
        memcpy(reference,(const void*)0x0478u,sizeof(reference));
        textcolor(COLOR_RED);
        gotoxy(0,3);
        for (column=0; column<40u; ++column) cputc(' ');
        textcolor(COLOR_GREEN);
        gotoxy(0,3);
        s64_ui_body_row_fast(chunk);
        for (column=0; column<40u; ++column) {
            if (reference[column] != ((volatile const unsigned char*)0x0478u)[column]) {
                volatile unsigned char* detail=(volatile unsigned char*)0xcf54u;
                detail[0]=chunk[column]; detail[1]=reference[column];
                detail[2]=((volatile const unsigned char*)0x0478u)[column];
                require(0,69);
            }
        }
        for (column=0; column<40u; ++column) require((colour[column]&15u)==COLOR_GREEN,70);
        used=0;
    }
}
static void wrapped_paragraph_edits(void) {
    static const unsigned char text[] = "longer text is still having issues on a full page. ";
    volatile unsigned char* timing = (volatile unsigned char*)0xcf46u;
    clock_t started, elapsed;
    unsigned char i;
    unsigned int start;
    static unsigned char screen[1000];
    s64_editor_init(&editor);
    for (i=0; i<18u; ++i) {
        require(s64_buffer_append(&editor.buffer,text,sizeof(text)-1u),53);
    }
    s64_editor_document_loaded(&editor);
    s64_ui_render(&editor);
    started=clock();
    for (i=0; i<8u; ++i) {
        require(s64_editor_insert(&editor,'X'),54);
        require(s64_ui_render_append(&editor,'X'),55);
        require(s64_editor_backspace(&editor),56);
        if (editor.local_edit) {
            s64_ui_render_edit(&editor);
        } else {
            s64_ui_render(&editor);
        }
    }
    elapsed=clock()-started;
    memcpy(screen, (const void*)0x0400u, sizeof(screen));
    s64_ui_render(&editor);
    require(!memcmp(screen, (const void*)0x0400u, sizeof(screen)),60);
    timing[0]=(unsigned char)elapsed;
    timing[1]=(unsigned char)(elapsed>>8);
    s64_editor_select_all(&editor);
    started=clock();
    require(s64_editor_copy(&editor,&clipboard),57);
    elapsed=clock()-started;
    timing[2]=(unsigned char)elapsed;
    timing[3]=(unsigned char)(elapsed>>8);
    s64_editor_clear_selection(&editor);
    started=clock();
    require(s64_editor_paste(&editor,&clipboard),58);
    s64_ui_render(&editor);
    elapsed=clock()-started;
    timing[4]=(unsigned char)elapsed;
    timing[5]=(unsigned char)(elapsed>>8);
    require(s64_buffer_length(&editor.buffer)==36u*(sizeof(text)-1u),59);
    for (start=0; start<s64_buffer_length(&editor.buffer); start+=sizeof(text)-1u) {
        require(s64_buffer_read(&editor.buffer,start,checked,sizeof(text)-1u)==sizeof(text)-1u
            && !memcmp(checked,text,sizeof(text)-1u),61);
    }
    checkpoint(69u);
}
static void full_screen_edits(void) {
    static const unsigned char line[] = "123456789 abcdefghijk abcdefghijk\n";
    volatile unsigned char* timing = (volatile unsigned char*)0xcf44u;
    clock_t started, elapsed;
    static unsigned char screen[1000];
    unsigned char i;
    s64_editor_init(&editor);
    for (i=0; i<27u; ++i) {
        require(s64_buffer_append(&editor.buffer, line, sizeof(line)-1u), 40);
    }
    s64_editor_document_loaded(&editor);
    require(s64_editor_go_to_line(&editor,20u),41);
    s64_editor_right(&editor);
    s64_ui_render(&editor);
    started=clock();
    for (i=0; i<8u; ++i) {
        require(s64_editor_insert(&editor,'X'),42);
        require(editor.local_edit,44);
        s64_ui_render_edit(&editor);
        require(s64_editor_backspace(&editor),43);
        require(editor.local_edit,45);
        s64_ui_render_edit(&editor);
    }
    elapsed=clock()-started;
    timing[0]=(unsigned char)elapsed;
    timing[1]=(unsigned char)(elapsed>>8);
    memcpy(screen, (const void*)0x0400u, sizeof(screen));
    s64_ui_render(&editor);
    require(!memcmp(screen, (const void*)0x0400u, sizeof(screen)),46);
    s64_editor_toggle_mark(&editor);
    s64_editor_right(&editor);
    s64_editor_right(&editor);
    require(s64_editor_copy(&editor,&clipboard),47);
    s64_editor_clear_selection(&editor);
    s64_ui_render(&editor);
    require(s64_editor_paste(&editor,&clipboard) && editor.local_edit,48);
    s64_ui_render_edit(&editor);
    memcpy(screen, (const void*)0x0400u, sizeof(screen));
    s64_ui_render(&editor);
    require(!memcmp(screen, (const void*)0x0400u, sizeof(screen)),49);
    s64_ui_message("Status message before edit");
    require(s64_editor_delete(&editor) && editor.local_edit,50);
    s64_ui_render_edit(&editor);
    memcpy(screen, (const void*)0x0400u, sizeof(screen));
    s64_ui_render(&editor);
    require(!memcmp(screen, (const void*)0x0400u, sizeof(screen)),51);
    require(s64_editor_newline(&editor) && !editor.local_edit,52);
    checkpoint(68u);
}
static unsigned char screen_before[1000];

static void sustained_typing(void) {
    static const unsigned char text[] =
        "Typing across wrapped rows should keep the entire paragraph intact. "
        "More words carry the cursor past the bottom row and onto another screen. "
        "The last sentence checks repeated wrapping. ";
    static unsigned char colour_before[920];
    volatile unsigned char* timing = (volatile unsigned char*)0xcf4cu;
    unsigned int offset, i, count, end, view, seed_size;
    unsigned char col, row, value;
    clock_t started, elapsed, total, longest;
    unsigned char hard_wrap, cached_reflow, compare_redraw;
    for (hard_wrap=0; hard_wrap<3u; ++hard_wrap) {
        s64_editor_init(&editor);
        seed_size=hard_wrap==2u ? 760u : 59968u;
        memset(chunk,'X',sizeof(chunk));
        for (offset=0; offset<seed_size; offset+=count) {
            count=seed_size-offset;
            if (count>sizeof(chunk)) count=sizeof(chunk);
            for (i=0; i<count; ++i) {
                if (!hard_wrap) chunk[i]=fixture_byte(offset+i);
                /* Dense page with a long last paragraph and short words. */
                else if (hard_wrap==2u) chunk[i]=offset+i<556u && (offset+i+1u)%70u==0u
                    ? '\n' : ((offset+i)%7u==6u ? ' ' : 'a');
            }
            require(s64_buffer_append(&editor.buffer,chunk,count),62);
        }
        s64_editor_document_loaded(&editor);
        s64_ui_render(&editor);
        total=0; longest=0; cached_reflow=0;
        for (i=0; i<sizeof(text)-1u; ++i) {
            value=text[i];
            view=editor.view_start; col=editor.view_cursor_column; row=editor.view_cursor_row;
            started=clock();
            require(s64_editor_insert(&editor,value),63);
            compare_redraw=editor.view_start!=view || editor.view_cursor_row!=row;
            if ((editor.view_start==view && (editor.view_cursor_row!=row
                || editor.view_cursor_column!=col+1u)) || !s64_ui_render_append(&editor,value)) {
                if (editor.local_edit) {
                    if (editor.local_edit==S64_EDIT_REDRAW_CACHED_TAIL && editor.view_start==view) {
                        cached_reflow=1;
                        compare_redraw=1;
                    }
                    s64_ui_render_edit(&editor);
                } else {
                    s64_ui_render(&editor);
                }
            }
            elapsed=clock()-started; total+=elapsed;
            if (elapsed>longest) longest=elapsed;
            if (compare_redraw) {
                memcpy(screen_before,(const void*)0x0400u,sizeof(screen_before));
                memcpy(colour_before,(const void*)0xd828u,sizeof(colour_before));
                s64_ui_render(&editor);
                require(!memcmp(screen_before,(const void*)0x0400u,sizeof(screen_before)),64);
                for (offset=0; offset<sizeof(colour_before); ++offset) {
                    require(!((colour_before[offset] ^
                        ((volatile const unsigned char*)0xd828u)[offset]) & 15u),68);
                }
            }
        }
        if (hard_wrap==2u) require(cached_reflow,70);
        end=s64_buffer_length(&editor.buffer);
        require(end==seed_size+sizeof(text)-1u,65);
        for (i=0; i<sizeof(text)-1u; ++i) {
            require(s64_buffer_char_at(&editor.buffer,seed_size+i)==text[i],66);
        }
        memcpy(screen_before,(const void*)0x0400u,sizeof(screen_before));
        s64_ui_render(&editor);
        require(!memcmp(screen_before,(const void*)0x0400u,sizeof(screen_before)),67);
        timing[0]=(unsigned char)total; timing[1]=(unsigned char)(total>>8);
        timing[2]=(unsigned char)longest; timing[3]=(unsigned char)(longest>>8);
        checkpoint(90u+hard_wrap);
    }
}

static void insert_after_distant_cursor_move(void) {
    static const unsigned char paragraph[] =
        "Here is a paragraph long enough to wrap across several rows of the screen. "
        "The middle is where an insertion can move whole words from one row to the next.\n";
    unsigned int i, position;
    const unsigned int length=380u*(sizeof(paragraph)-1u);
    s64_editor_init(&editor);
    for (i=0; i<380u; ++i) {
        require(s64_buffer_append(&editor.buffer,paragraph,sizeof(paragraph)-1u),71);
    }
    require(s64_buffer_move_cursor(&editor.buffer,0u),72);
    s64_editor_document_loaded(&editor);
    require(s64_editor_point(&editor,16u,20u,0u),73);
    position=s64_buffer_cursor(&editor.buffer);
    require(position>=128u && editor.buffer.gap_start>position
        && editor.buffer.gap_start-position>58000u,74);
    s64_ui_render(&editor);
    require(s64_editor_insert(&editor,'X'),75);
    require(s64_buffer_length(&editor.buffer)==length+1u
        && s64_buffer_char_at(&editor.buffer,position)=='X',76);
    for (i=position-128u; i<position+128u; ++i) {
        require(s64_buffer_char_at(&editor.buffer,i+(i>=position))
            ==paragraph[i%(sizeof(paragraph)-1u)],77);
    }
    if (editor.local_edit) s64_ui_render_edit(&editor); else s64_ui_render(&editor);
    memcpy(screen_before,(const void*)0x0400u,sizeof(screen_before));
    s64_ui_render(&editor);
    require(!memcmp(screen_before,(const void*)0x0400u,sizeof(screen_before)),78);
    checkpoint(93u);
}

static void syntax_append_space(void) {
    static const char* prefixes[]={"a","##","-"};
    static const unsigned char colours[]={COLOR_WHITE,COLOR_CYAN,COLOR_GREEN};
    unsigned char n,fast;
    s64_ui_syntax_colours=1u;
    for (n=0; n<3u; ++n) {
        s64_editor_init(&editor);
        require(s64_buffer_append(&editor.buffer,(const unsigned char*)prefixes[n],strlen(prefixes[n])),95);
        s64_editor_document_loaded(&editor);
        s64_ui_render(&editor);
        require(s64_editor_insert(&editor,' '),96);
        fast=s64_ui_render_append(&editor,' ');
        require(fast==(n==0u),97);
        if (!fast) s64_ui_render(&editor);
        require((*(volatile unsigned char*)0xd828u&15u)==colours[n],98);
        require(s64_editor_insert(&editor,'x'),100);
        require(s64_ui_render_append(&editor,'x'),101);
        require((*(volatile unsigned char*)(0xd828u+strlen(prefixes[n])+1u)&15u)
            ==(n==1u?COLOR_CYAN:COLOR_WHITE),102);
        require(s64_editor_newline(&editor),103);
        require(s64_ui_render_append(&editor,'\n'),104);
        require(s64_editor_insert(&editor,'y'),105);
        require(s64_ui_render_append(&editor,'y'),106);
        require((*(volatile unsigned char*)0xd850u&15u)==COLOR_WHITE,107);
        memcpy(screen_before,(const void*)0x0400u,sizeof(screen_before));
        s64_ui_render(&editor);
        require(!memcmp(screen_before,(const void*)0x0400u,sizeof(screen_before)),99);
    }
    s64_ui_syntax_colours=0u;
}

int main(void) {
    static const unsigned int sizes[]={@SIZES@};
    unsigned char n,i,group;
    char prompt[64];
    STAGE=0; ACK=0; FAIL=0; VISUAL=0;
    MAIL_READY=0x56a9u;
    require(s64_reu_probe(),4);
    compare_body_painter();
    s64_ui_init(0);
    full_screen_edits();
    wrapped_paragraph_edits();
    sustained_typing();
    insert_after_distant_cursor_move();
    syntax_append_space();
    for(n=0;n<sizeof(sizes)/sizeof(sizes[0]);++n) {
        fixture(sizes[n]);
        for(i=0;i<3u;++i) {
            s64_ui_show_help(); s64_ui_render(&editor); exact(5);
            if(length==64u) blank_tail(3u);
        }
        checkpoint(10u+n);
        for(group=0;group<S64_MENU_GROUPS;++group) {
            s64_ui_begin_overlay();
            s64_menu_render(group,0u);
            s64_ui_render(&editor); exact(6);
            if(length==64u) blank_tail(3u);
        }
        checkpoint(20u+n);
        s64_editor_select_all(&editor);
        require(s64_editor_copy(&editor,&clipboard),7);
        require(clipboard.length==length,8); exact(9);
        require(s64_editor_cut(&editor,&clipboard),10);
        require(s64_buffer_length(&editor.buffer)==0u,11);
        s64_ui_render(&editor); blank_tail(2u);
        checkpoint(30u+n);
        s64_ui_show_help(); s64_ui_render(&editor); blank_tail(2u);
        require(s64_editor_paste(&editor,&clipboard),12); exact(13);
        s64_ui_render(&editor);
        checkpoint(40u+n);
        /* Replace a whole selection with the same-size clipboard at capacity. */
        s64_editor_select_all(&editor);
        require(s64_editor_paste(&editor,&clipboard),14); exact(15);
        s64_ui_render(&editor);
        checkpoint(50u+n);
    }
    fixture(1024u);
    s64_editor_toggle_word_wrap(&editor);
    require(s64_editor_go_to_line(&editor,24u),28);
    require(editor.view_cursor_row==0u && editor.view_start==920u,29);
    s64_editor_toggle_word_wrap(&editor);
    require(s64_editor_go_to_line(&editor,1u),30);
    require(s64_editor_point(&editor,1u,10u,0u)
        && s64_editor_point(&editor,0u,5u,1u),31);
    require(editor.line==1u && editor.column==6u
        && editor.view_cursor_row==0u && editor.view_cursor_column==5u
        && s64_editor_selection_start(&editor)==5u
        && s64_editor_selection_end(&editor)==50u,32);
    s64_editor_clear_selection(&editor);
    s64_editor_toggle_insert(&editor);
    require(s64_editor_insert(&editor,'!')
        && s64_buffer_length(&editor.buffer)==length
        && s64_buffer_char_at(&editor.buffer,5u)=='!',33);
    require(s64_editor_undo(&editor),34);
    exact(35);
    s64_editor_init(&editor);
    memset(chunk, 'x', sizeof(chunk));
    for (i=0;i<16u;++i) {
        require(s64_buffer_append(&editor.buffer,chunk,sizeof(chunk)),36);
    }
    s64_editor_document_loaded(&editor);
    require(editor.view_start>0u,37);
    s64_editor_toggle_word_wrap(&editor);
    require(editor.view_start==0u && editor.view_cursor_row==0u
        && editor.view_cursor_column==39u,38);
    checkpoint(67u);
    fixture(64u);
    checkpoint(60u);
    require(!s64_ui_prompt_text("FIND:",prompt,sizeof(prompt)),16);
    require(prompt[0]==0,17);
    s64_ui_render(&editor); exact(18); blank_tail(3u);
    checkpoint(61u);
    require(!s64_ui_prompt_yes_no("DISCARD CHANGES? Y/N"),19);
    s64_ui_render(&editor); exact(20); blank_tail(3u);
    checkpoint(62u);
    require(s64_ui_prompt_text("FIND:",prompt,sizeof(prompt)),21);
    require(strlen(prompt)==50u,22);
    s64_ui_render(&editor); exact(23); blank_tail(3u);
    checkpoint(63u);
    for (n=1u;n<=3u;++n) {
        checkpoint(70u+n);
        require(s64_ui_select_document_kind()==n,24);
        document.kind=(S64DocumentKind)n;
        s64_ui_init(&document); s64_ui_render(&editor); exact(25);
        checkpoint(80u+n);
    }
    checkpoint(74u);
    require(!s64_ui_select_document_kind(),26);
    s64_ui_render(&editor); exact(27);
    checkpoint(84u);
    STAGE=0xa5u;
    for(;;) {}
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--rom-dir", type=Path)
    mode.add_argument("--build-only", action="store_true", help="Check that the diagnostic links without running VICE")
    parser.add_argument("--port", type=int, default=6595)
    parser.add_argument("--sizes", type=int, nargs="+", default=[64,1024,16384,60000,61440])
    args = parser.parse_args()
    if not 1 <= len(args.sizes) <= 5 or any(size < 1 or size > 61440 for size in args.sizes):
        parser.error("Choose one to five fixture sizes between 1 and 61440 bytes")
    out = ROOT / "client/build/editor-interactions-vice"
    out.mkdir(parents=True, exist_ok=True)
    source, prg = out / "interactions.c", out / "interactions.prg"
    source.write_text(HARNESS.replace("@SIZES@", ",".join(f"{size}u" for size in args.sizes)))
    names = ("ui.c", "ui_status.s", "menu.c", "editor.c",
             "buffer_reu.c", "history_reu.c", "clipboard.c", "charset.c", "platform/reu.c",
             "platform/reu_dma.s")
    source_hashes = {name: hashlib.sha256((ROOT / "client/src" / name).read_bytes()).hexdigest()
                     for name in names}
    copied_sources = []
    for name in names:
        copy = out / "sources" / name
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / "client/src" / name, copy)
        copied_sources.append(str(copy))
    # Keep the mailbox above the diagnostic image, BSS and software stack.
    subprocess.run(["cl65", "-t", "c64", "-Os", "-Wl", "-D,__HIMEM__=0xCF00", "-DS64_REU_BUFFER=1",
                    "-DS64_NATIVE_PETSCII=1", "-DS64_INDEPENDENT_EDITOR=1",
                    "-I", str(ROOT / "client/src"),
                    "-I", str(ROOT / "client/src/platform"),
                    "-m", str(out / "interactions.map"),
                    "-o", str(prg), str(source),
                    *copied_sources], check=True)
    if args.build_only:
        print(f"Editor interaction diagnostic linked: {prg}")
        return
    command = ["xvfb-run", "-a", "x64sc", "+sound", "-warp", "-reu", "-reusize", "16384",
               "-autostartprgmode", "1", "-binarymonitor",
               "-binarymonitoraddress", f"ip4://127.0.0.1:{args.port}"]
    for name in ("basic", "kernal", "chargen"):
        command += [f"-{name}", str(args.rom_dir / f"{name}.rom")]
    stages = []
    report_path = out / "report.json"
    def save_report(complete=False):
        report_path.write_text(json.dumps(dict(
            scope=__doc__, complete=complete,
            fixture_sizes=args.sizes,
            source_sha256=source_hashes,
            sha256=hashlib.sha256(prg.read_bytes()).hexdigest(), stages=stages), indent=2)+"\n")
    save_report()
    with (out / "vice.log").open("w") as log:
        process = subprocess.Popen(command + ["-autostart", str(prg)], stdout=log, stderr=log)
        monitor = None
        try:
            monitor = wait_for_monitor("127.0.0.1", args.port, 20)
            deadline = time.monotonic() + 240
            while monitor.read_memory(0xcf58, 0xcf59) != bytes((0xa9, 0x56)):
                if time.monotonic() >= deadline:
                    raise AssertionError("VICE diagnostic did not initialize its mailbox")
                monitor.resume()
                time.sleep(0.02)
            while time.monotonic() < deadline:
                stage, ack, failure, visual = monitor.read_memory(0xcf40, 0xcf43)
                if failure:
                    if failure == 69:
                        raw = monitor.read_memory(0xcf54, 0xcf56)
                        raise AssertionError(f"PETSCII 0x{raw[0]:02x}: conio 0x{raw[1]:02x}, painter 0x{raw[2]:02x}")
                    raise AssertionError(f"stage {stage}, failure {failure}: {screen(monitor)!r}")
                if stage == 0xa5:
                    break
                if stage and stage != ack:
                    text = screen(monitor)
                    if stage in (81, 82, 83, 84):
                        expected = {81: "8TML", 82: "8SS", 83: "TEXT", 84: "TEXT"}[stage]
                        assert expected in text[:40], (stage, text[:40])
                    stages.append(dict(stage=stage, blank_tail_failure=bool(visual),
                                       screen_rows=[text[i:i+40] for i in range(0,1000,40)]))
                    if stage == 68:
                        ticks = int.from_bytes(monitor.read_memory(0xcf44, 0xcf45), "little")
                        stages[-1]["eight_insert_backspace_pairs_jiffies"] = ticks
                        print(f"Full-screen insert/backspace pairs: {ticks} jiffies", flush=True)
                    if stage == 69:
                        raw = monitor.read_memory(0xcf46, 0xcf4b)
                        for index, operation in enumerate(("insert_backspace_pairs", "copy", "paste_and_redraw")):
                            ticks = int.from_bytes(raw[index*2:index*2+2], "little")
                            stages[-1][operation + "_jiffies"] = ticks
                            print(f"Wrapped paragraph {operation}: {ticks} jiffies", flush=True)
                    if stage in (90, 91, 92):
                        status = text[-40:]
                        expected = {90: "LN 01500 COL 00194", 91: "LN 00001 COL 60154",
                                    92: "LN 00008 COL 00456"}[stage]
                        assert status.startswith(expected), (stage, status)
                        raw = monitor.read_memory(0xcf4c, 0xcf4f)
                        total = int.from_bytes(raw[:2], "little")
                        longest = int.from_bytes(raw[2:], "little")
                        stages[-1].update(total_jiffies=total, longest_keystroke_jiffies=longest)
                        print(f"Large document stage {stage}: {total} jiffies total, "
                              f"{longest} jiffies longest keystroke", flush=True)
                    save_report()
                    print(f"checkpoint {stage}: blank_tail_failure={bool(visual)}", flush=True)
                    deadline = time.monotonic() + 240
                    monitor.write_memory(0xcf41, bytes([stage]))
                    monitor.resume()
                    if stage in (60, 61, 62):
                        time.sleep(0.15)
                        values = b"CANCELLED\x03" if stage == 60 else b"N" if stage == 61 else b"A"*50+b"\r"
                        for value in values:
                            key(monitor, value)
                            time.sleep(0.025)
                    elif stage in (71, 72, 73, 74):
                        time.sleep(0.15)
                        key(monitor, ord(str(stage - 70)) if stage != 74 else ord("0"))
                else:
                    monitor.resume()
                time.sleep(0.02)
            else:
                raise AssertionError(f"Timeout at stage {stage}, screen={screen(monitor)!r}")
        finally:
            if monitor:
                monitor.quit()
                monitor.close()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    visual_failures = [item["stage"] for item in stages if item["blank_tail_failure"]]
    if visual_failures:
        raise AssertionError(f"Stale menu/Help/tail text at stages {visual_failures}; see report.json")
    save_report(complete=True)
    print(f"{len(stages)} checkpoints: exact REU clipboard/source, prompts and redraws passed; {out}")


if __name__ == "__main__":
    main()
