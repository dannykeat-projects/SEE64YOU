# SEE64YOU work queue

Use the [release handover](docs/C64U-RELEASE-HANDOVER.md) for build, package and hardware procedures. Record evidence against the tested commit and package hashes. [GitHub releases](https://github.com/dannykeat-projects/SEE64YOU/releases) identify published builds.

## Editor and storage

- [ ] Compare fresh and post-delete documents with identical text and cursor. Measure physical first-key and sustained latency, wrap/reflow, reverse clicks, fast drags and scrolling. Verify first-body-line Delete, saved bytes and clean BASIC return.
- [ ] Exercise physical C64/USB keyboard and mouse controls on the matched package, including New/Open, overwrite, Link and recovery choices.
- [ ] Verify cold-power reopen and interrupted save/recovery on disposable data. Resolve stale first-sector readback before executing a USB-only package.

## Publisher

- [ ] Reproduce the reported 8TML upload error with a sanitized failing document. Capture the operation, server status and normalized byte count. Check remote state before retrying any uncertain write. A successful create with a different source is recorded in the [prior acceptance notes](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).
- [ ] Exercise invalid key, failed Network target `$03` connect, reconnect, cancellation and socket cleanup on an independent endpoint. Verify Settings import, remote paging, replacement and relative links in an external reader.

## Release and compatibility

- [ ] Track upstream draft changes and validator redistribution licensing. Keep literal source access, supported transport and safe local storage as prerequisites for any download-to-edit proposal.
- [ ] Trace remaining launcher/legacy callers and verify machine restoration before retiring compatibility code.

Prior host measurements and firmware-specific receipts are preserved in the [candidate ledger](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).

## Editor responsiveness follow-up

- [x] Reproduced full-screen insert/backspace latency and reused the existing viewport for edits confined to one short wrapped row. Avoided repainting the document after Copy. VICE measured 281 jiffies on alpha.10 and 59 jiffies in the candidate for eight insert/backspace pairs on the same 27-line fixture.
- [x] Synchronized the initial 8TML template cursor and viewport. VICE reproduced typing over the visible opening delimiter when the page first filled and verified the correction.
- [x] Reused the visible prefix for edits within a wrapped paragraph and kept the last screenful while wrapping forward for paste. The VICE fixture went from 332 to 36 jiffies for eight insert/backspace pairs and from 109 to 47 for paste and redraw.
- [x] Typed 185 characters into two 59,968-byte fixtures in VICE and checked the exact suffix and screen after wrapping. For a single long logical line, the worst keystroke dropped from 919 to 35 jiffies. The status bar now shows five-digit line and column positions.
- [x] Profiled the slowest keystroke in each 60 KB VICE fixture. The ordinary document spent 13 jiffies in the edit model and 15 drawing. The single logical line spent 15 in the model and 20 drawing. These timings exclude the production overlay dispatcher and physical input.
- [x] Reused visible row boundaries and shifted intact rows for one-row append scrolling. VICE matched a full redraw for screen and colour RAM and verified the typed bytes. The 60 KB typing fixtures took 315 and 345 jiffies in total, down from 357 and 409. Worst keystrokes measured 28 and 35 jiffies.
- [x] Bounded redraw deferral during queued typing. The input probe exercises typing in queue order, modifiers, the redraw deadline and jiffy rollover.
- [x] Preserved completed temporary files when Ultimate-DOS loses the close reply. Added fault checks for partial save, replacement paste and multi-block undo, with exact source and recovery bytes.
- [x] Verified 17 wrapped lines and queued Delete/Return on the shipping SD Editor. Save and recovery returned the expected bytes. Verified the installed ten-file candidate and preserved the original user files, publishing configuration, key and machine settings.
- [x] Shared visible row boundaries between wrapping and redraw. On the dense VICE fixture, the worst keystroke fell from 29 to 23 jiffies and the model portion fell from 13 to 7. The screen and typed bytes matched the full-redraw reference.
- [x] Drew unselected body rows directly to screen and colour RAM and removed redundant blanking before wrapped row reads. VICE compared the painter against conio. The dense fixture's worst keystroke fell from 23 to 18 jiffies. Drawing fell from 16 to 11 jiffies at that keystroke.
- [x] Profiled the installed redraw code in VICE. All four dense-page scrolls reused displayed rows and peaked at 11 jiffies. The 18-jiffy keystroke was a full redraw after a wrap shifted the cursor column without scrolling. The first edit in a distant paragraph spent 165 of 170 jiffies moving 58,260 gap-buffer bytes. Subsequent edits at the same location peaked at six jiffies.
- [x] Used 128-byte REU transfers for a gap move before a single-character insertion. VICE moved 58,260 bytes in 82 jiffies, down from 165. The first insertion and redraw took 88 jiffies, down from 170.
- [x] Kept the unchanged rows on screen when appending rewraps the last word within the same viewport. The dense VICE fixture's worst keystroke fell from 18 to 12 jiffies, with redraw down from 11 to 6 on that keystroke. All four one-row scrolls still reused displayed rows.
- [x] Installed the REU gap and wrap redraw candidate on SD after checking queued typing, save, and recovery on the C64 Ultimate. All ten installed files matched, and the document inventory, publishing configuration, key, and machine state were verified.
- [x] Used the full 159-byte scratch buffer for single-character gap moves. The first edit after a 58,260-byte move took 73 VICE jiffies, down from 88 with 128-byte transfers. Dense-page wrap redraw still peaked at 12 jiffies.
- [ ] Compare hands-on typing, deletion and paste on the C64 Ultimate. Include the first edit after a large cursor jump, a word that rewraps without scrolling, a newline at the bottom of the viewport, and a large paste.

## Completed for alpha.10

- [x] Corrected viewport jumps with wrap off, including after switching from a wrapped long line. Reused position information for backward clicks. In the 60,000-byte single-line host fixture, a one-row backward click fell from 793 to 22 REU reads.
- [x] Made single-byte overwrite and typed selection replacement commit only after a successful store. Covered failure, retry and undo in host tests.
- [x] Added Publisher mouse buttons for file and target selection, paging, filename prompts and explicit confirmation. Verified current T8wn draft filename rules and the supported publishing operations.
- [x] Updated installation and user guides and fixed documentation links in the release downloads.
