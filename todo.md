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

## Completed for alpha.10

- [x] Corrected viewport jumps with wrap off, including after switching from a wrapped long line. Reused position information for backward clicks. In the 60,000-byte single-line host fixture, a one-row backward click fell from 793 to 22 REU reads.
- [x] Made single-byte overwrite and typed selection replacement commit only after a successful store. Covered failure, retry and undo in host tests.
- [x] Added Publisher mouse buttons for file and target selection, paging, filename prompts and explicit confirmation. Verified current T8wn draft filename rules and the supported publishing operations.
- [x] Updated installation and user guides and fixed documentation links in the release downloads.
