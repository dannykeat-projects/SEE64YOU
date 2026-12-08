# SEE64YOU work queue

Use the [release handover](docs/C64U-RELEASE-HANDOVER.md) for build, package and hardware procedures. Record evidence against the tested commit and package hashes. Completed work and validation are recorded in the [GitHub release notes](https://github.com/dannykeat-projects/SEE64YOU/releases) and the [alpha.11 Editor PR](https://github.com/dannykeat-projects/SEE64YOU/pull/84).

## Prioritized Editor findings

### Data preservation and error reporting

- [x] **Preserve the active document when Open fails validation.** The independent Editor stages incoming content in a separate REU bank. Host checks cover invalid content, oversized input and a failed close. On the C64 Ultimate, a rejected malformed file left the unsaved edit and cursor in place, and Save As preserved the edit byte for byte.
- [x] **Stop wrapping a search after a failed REU read.** Host fault injection verifies Find Next and Find Previous stop with the cursor and selection unchanged.
- [x] **Report interrupted Replace All accurately.** The command distinguishes refusal from interruption and returns the number of completed replacements. The fault test verifies the surviving bytes and the cleared history after a partial edit. [Fault fixture](client/tests/editor_format_fault_test.c)

### Responsiveness and controls

- [x] **Shorten Word Right and Page Up on long wrapped lines.** The same 16 KiB SD fixture on the C64 Ultimate over Ethernet measured median Word Right at 3.17 → 2.34 seconds and Page Up at 2.07 → 0.14 seconds, with three trials per build. All expected cursor columns matched, and the recovered source saved byte for byte. VICE verified the native word classifier and exact navigation targets.
- [x] **Skip the already scanned prefix on maximum-length Word Right.** On the same 61,440-byte SD fixture over Ethernet, median Word Right from the midpoint fell from 8.00 to 2.48 seconds over three trials per build. A paired line-start run fell from 15.91 to 4.56 seconds. The 60,000-byte VICE model benchmark fell from 8.02 to 2.27 seconds. SD and USB shipping fit passed.
- [x] **Reduce the cost of scanning long words.** From the start of the same 61,440-byte SD fixture, median Word Right fell from 4.56 to 2.59 seconds over three C64 Ultimate Ethernet runs per build. All jumps reached the expected column. The 60,000-byte VICE model benchmark fell from 2.27 to 1.23 seconds. Both shipping builds passed, with 3 bytes free in MODEL.
- [x] **Reclaim MODEL space and shorten the forward scan.** The same line-start Ethernet benchmark fell from a median of 2.59 to 2.19 seconds over three runs per build. Every jump reached the expected column and the hardware Save As matched the source byte for byte. A host test verified that an injected REU read failure preserved the cursor and MARK. SD and USB shipping fit passed with 46 bytes free in MODEL, up from 3.
- [ ] **Measure word and page latency with physical input.** The 16 KiB and maximum-length Ethernet comparisons use firmware-injected input.
- [x] **Speed up backward Go to Line and Find Previous.** On the 60,000-byte short-line fixture, direct PAL VICE measured the backward jump from the midpoint to line 2 at 4.12 seconds, down from 7.30. A reverse search miss from the midpoint fell from 4.95 to 1.93 seconds.
- [x] **Batch DOS writes on large saves.** A 60 KiB Save As on the same C64 Ultimate and SD card fell from 81.55 to 25.97 seconds. The editor sends 120 write commands for that file, down from 960. Exact readback, collision refusal and recovery checks passed.
- [x] **Use block conversion for LF input from DOS.** A 60 KiB Open fell from 54.48 to 34.68 seconds on the same hardware. Reopen, CRLF normalization and exact SD byte checks passed.
- [x] **Restore the status layout after a transient message.** VICE screen checks and the shipping Editor on the C64 Ultimate verify that cursor movement and append typing restore complete line and column labels after `Nothing selected`. The hardware check then saved and byte-verified a source spanning two DOS write blocks.
- [x] **Accept a queued Ctrl+O after Ctrl is released.** The Ethernet baseline ignored a queued `$0F` with the modifier clear. The candidate opened the dialog with that same input on the C64 Ultimate, and a plain O saved as text. VICE covers both outcomes.
- [ ] **Trace the first physical Ctrl+O after startup.** A prior remote tap left the buffer modified. The latest Ethernet baseline ignored the first remote tap and opened normally on four later taps and a held chord. The edit did not recur, and the isolated KERNAL probe produced no capture. Capture the incoming key byte if a physical tap reproduces it.
- [x] **Try optional 8TML syntax colours and a Heading menu action.** The SD package on the C64 Ultimate verified cyan headings, yellow bold spans, green list dashes, inverse selection and exact saved bytes after applying Heading. Colours start off each session. A same-fixture VICE probe measured 483 ticks for 726 ordinary input characters and 427 ticks for 35 mixed full redraws with colours off, matching the baseline. Colours on took 499 and 539 ticks respectively.
- [x] **Reduce colour-on redraw cost.** Wrapped rows reuse the preceding newline test and the native delimiter scan skips ordinary text. On the C64 Ultimate, the median full redraw after leaving Help fell from 269 to 237 ms with colours on. Colours off measured 209 and 207 ms. Each median uses six Ethernet-assisted trials. The same 35 VICE redraws fell from 539 to 497 ticks with colours on.
- [x] **Correct the F8 Help description of Delete modifiers.** Help distinguishes the Ctrl+Delete word command from Commodore+Delete forward deletion.

## Editor and storage

- [ ] Compare physical Editor latency against a baseline package. Include arrows and End on long wrapped lines, Go to Line and Replace All in large files, the first edit after a jump, in-place rewrap, a newline at the viewport bottom, and large paste and Save. Compare fresh and post-delete documents with identical text and cursor. Exercise reverse clicks, fast drags and scrolling. Verify first-body-line Delete, exact saved bytes and clean BASIC return.
- [ ] Exercise physical C64/USB keyboard and mouse controls on the matched package, including New/Open, overwrite, Link and recovery choices.
- [x] **Restore numbered BASIC line entry after Editor exit.** On the C64 Ultimate over Ethernet, the baseline left the Editor's SYS line link in a workspace whose pointers described an empty program. Line entry then stalled with eight queued bytes. The candidate restored the zero link. The same four numbered lines could be entered, listed and run in clean BASIC and after both a clean Editor exit and Save & Exit. The saved document matched the expected bytes.
- [ ] Verify cold-power reopen and interrupted save/recovery on disposable data. Resolve stale first-sector readback before executing a USB-only package.

## Publisher

- [x] **Guide users through choosing source, choosing target and reviewing publication.** Typing a target name skips the server list. On the C64 Ultimate over Ethernet, the SD package selected a local source and kept the target when the chooser was cancelled. Against a disposable endpoint, cancelling create left the file absent, confirmed create uploaded exact bytes, and cancelling replace preserved them.

- [ ] Reproduce the reported 8TML upload error with a sanitized failing document. Capture the operation, server status and normalized byte count. Check remote state before retrying any uncertain write. A successful create with a different source is recorded in the [prior acceptance notes](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).
- [ ] Exercise invalid key, failed Network target `$03` connect, reconnect, cancellation and socket cleanup on an independent endpoint. Verify Settings import, remote paging, replacement and relative links in an external reader.

## Release and compatibility

- [ ] **Make hardware validation recover cleanly from long runs.** The harness now refreshes FTP before native readback and cleanup. The baseline shipping Save outlasted the 70-second screen wait. Allow longer shipping saves to reach BASIC before cleanup, and integrate the native-DOS method for staging zero-byte recovery fixtures on firmware that refuses the FTP upload.
- [ ] Track upstream draft changes and validator redistribution licensing. Keep literal source access, supported transport and safe local storage as prerequisites for any download-to-edit proposal.
- [ ] Trace remaining launcher/legacy callers and verify machine restoration before retiring compatibility code. The full native validation matrix is blocked by the retained `editor-overlay-fit` target, which exceeds the MODEL and PUBLICATION limits at `85e640f`. The independent package has its own fit gate.

Prior host measurements and firmware-specific receipts are preserved in the [candidate ledger](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).
