# Editor

The Editor is a keyboard-first, offline source editor for C64 Ultimate. One editing engine supports `.8tml` documents, literal `.8ss` stylesheets, and general text (default `.txt`, with safe explicit extensions such as `.md`). New 8TML source starts with an editable version/title header; new 8SS and text files start empty. All formats share the 61,440-byte REU-backed gap buffer and 16 levels of history.

## User interface

The 40×25 screen provides File, Edit, Search and Format menus. File → New prompts **1 8TML**, **2 8SS**, **3 Text**, or **0 Cancel**. The current file type appears on the top bar. Commodore+M opens the menu bar; arrow keys navigate, Return selects. F8 opens Help and closes back to the document. The standalone Publisher runs separately; the Editor has no publishing menu.

Click in the text to place the cursor. Hold the left mouse button and drag across character cells to select text. Moving the cursor with an arrow key clears a mouse selection. With MARK active, the arrow keys extend or shrink the selection.

With word wrap enabled, a word that would cross the right margin moves to the next screen row. An unbroken word wider than the screen splits at the margin. These visual breaks leave the saved text unchanged.

With word wrap off, Up and Down remember the preferred column. Moving to a shorter line stops at its end. Moving back to a longer line restores the preferred column, even on lines over 32,767 characters long.

Go to Line counts source lines from 1. It moves to the start of the requested line, including after Undo or Redo. Wrapped rows do not add line numbers.

F1 toggles MARK selection; F3 copies, F5 cuts, F7 pastes. Ctrl+S saves and Ctrl+Shift+S uses Save As where the keyboard mapping supports those chords. Ctrl+O opens; Ctrl+F searches; F2/F4 repeat the search; Ctrl+H or F6 replaces; Ctrl+G goes to a line; Ctrl+Delete deletes back to the previous Ctrl+Left word boundary as one undoable edit, or deletes the active selection; Ctrl+Z / Ctrl+Shift+Z undo/redo; Ctrl+W toggles visual word wrap. See [input](INPUT.md) for C64/USB mapping and physical acceptance limitations.

The 8TML Format menu provides Bold, Italic, List, Link and Heading. **Heading** toggles a level-one heading on the current line. **Format → Link** (Ctrl+K where mapped) inserts `[text](destination)` as ordinary source text. Mark up to 80 characters first to use the selection as the link label, or enter a label at the prompt. Supply a relative `.8tml` path or an `http://` / `https://` URL. With no selection, using Link when the cursor is inside a simple existing link changes its URL, preserving the label. RUN/STOP cancels prompts, and Undo reverses the completed link edit. The native URL prompt accepts up to 254 characters. Type longer links directly into the source. For 8SS and general text, type all source directly. The Editor preserves unknown metadata and markup.

**Format → Syntax Colours** toggles display-only highlighting for 8TML. It starts off each session. Heading rows appear cyan, complete on-screen `**bold**` spans yellow, and leading list dashes green. The Editor keeps every marker visible and uses reverse video for selections. Highlighting is limited to the visible screen row and can also colour matching punctuation in literal text.

RUN/STOP and File → Exit require confirmation even when the document is saved. A dirty document offers Save / Discard / Cancel; failures keep the Editor open.

If a text prompt shows **Too long**, press DEL to shorten the entry or RUN/STOP to cancel. Return waits until the entry is corrected. Replace All displays **Replacing...** while it works. Supplying the same search and replacement text leaves the document and undo history intact.

Replace and Replace All commit the replacement only after the REU write succeeds, even when the document is nearly full. If the write is refused, the current match survives and earlier replacements remain. After an interruption, check the reported count and inspect the text before saving.

## Persistence and safety

The Editor saves on explicit command only; **no periodic autosave or idle-time disk write** occurs. Recovery snapshots live at the package root: `SEE64YOU.REC` (8TML), `SEE64YOU.8SS.REC` (8SS) and `SEE64YOU.TXT.REC` (text). A failed read must not destroy them. If multiple snapshot types exist, the Editor refuses an ambiguous recovery instead of choosing one. Unsaved new text is not automatically backed up. Save/Save As use checked storage and collision safeguards; completed temporary files may remain recoverable after a failed rename.

**Open requires an exact filename**, including the extension where present. If reading or validating the file fails, the current document stays open, including unsaved edits. File → Save As adds `.8tml`, `.8ss`, or `.txt` to an extensionless name according to the current file type. An explicit safe suffix (such as `README.md` or `notes.ini`) is kept; explicit `.8tml` or `.8ss` selects that format's validation rules. Invalid 8TML content cannot be saved under an 8TML suffix. Opening a `.tmp` or `.bak` file preserves its underlying type, but a temporary copy requires Save As to a normal filename. Publisher loads `.8tml`, `.8ss` and `.txt`; its extensionless-filename convenience still appends `.8tml`. Other text suffixes remain local; Save As `.txt` to publish their literal text.

Replacement saves retain the original as `<filename>.bak` until the new file is installed. A failed final rename attempts to restore the original and preserves the completed `<filename>.tmp`. If Ultimate-DOS loses the temporary file close reply, the Editor keeps the temporary for inspection. If either recovery file already exists, “Recover .tmp/.bak first” blocks writing. Inspect those copies and save recovered text under a new name before removing them explicitly. For a recovery filename longer than the Editor's 33-character path limit, first copy it to a shorter name using an external file manager. See [runtime](C64U-RUNTIME.md) for failure and recovery details.

Copy/cut/paste supports the 61,440-byte document and clipboard limit. Copy shows `Copied` in the status row and keeps the selection active. If a paste exceeds the available capacity, the Editor keeps the original selection and text. Undo history is bounded, so a large edit may not be undoable. Help and menu dismissal repaint the covered document rows, including blank rows below short documents. Switching between Insert and Overwrite immediately updates the status row. As you type, the line, column and modified indicator update in place.

An interrupted REU paste, Format command, replacement or undo/redo can leave partial changes. The Editor reports failure and, when the operation may have changed text, marks the document unsaved and discards unreliable undo history. Inspect the remaining text and save a separate copy before continuing. An over-capacity paste preserves the existing text and selection.

If a document REU read reports failure, `REU ERR Y=exit` blocks further editing and saving. Press Y to return to BASIC through normal machine-state restoration; N or RUN/STOP leaves the error prompt active. Existing source and recovery files are retained. Relaunch and reopen a known-good disk copy; unsaved REU changes are not automatically recovered. The error remains latched even if a later transfer succeeds. This handles reported transfer failures; it does not detect silent REU corruption or prove hardware fault detection.

At startup press **Y** to open the recovery snapshot, **D** to discard it, or **RUN/STOP** to keep it on disk for the next session. Save recovered source explicitly. If a save reports a retained `.bak`, the new file was installed. Resolve the backup before saving to the same name again. If rollback fails, the prior source is in `.bak` and the completed replacement is in `.tmp`.

For setup and a full first-document example see [installation](INSTALL.md).
