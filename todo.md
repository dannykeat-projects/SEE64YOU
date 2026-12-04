# SEE64YOU work queue

Use the [release handover](docs/C64U-RELEASE-HANDOVER.md) for build, package and hardware procedures. Record evidence against the tested commit and package hashes. Completed work and validation are recorded in the [GitHub release notes](https://github.com/dannykeat-projects/SEE64YOU/releases) and the [alpha.11 Editor PR](https://github.com/dannykeat-projects/SEE64YOU/pull/84).

## Editor and storage

- [ ] Compare fresh and post-delete documents with identical text and cursor. Measure physical first-key and sustained latency, including the first edit after a large cursor jump, in-place rewrap, a newline at the viewport bottom and a large paste. Exercise reverse clicks, fast drags and scrolling. Verify first-body-line Delete, saved bytes and clean BASIC return.
- [ ] Exercise physical C64/USB keyboard and mouse controls on the matched package, including New/Open, overwrite, Link and recovery choices.
- [ ] Verify cold-power reopen and interrupted save/recovery on disposable data. Resolve stale first-sector readback before executing a USB-only package.

## Publisher

- [ ] Reproduce the reported 8TML upload error with a sanitized failing document. Capture the operation, server status and normalized byte count. Check remote state before retrying any uncertain write. A successful create with a different source is recorded in the [prior acceptance notes](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).
- [ ] Exercise invalid key, failed Network target `$03` connect, reconnect, cancellation and socket cleanup on an independent endpoint. Verify Settings import, remote paging, replacement and relative links in an external reader.

## Release and compatibility

- [ ] Track upstream draft changes and validator redistribution licensing. Keep literal source access, supported transport and safe local storage as prerequisites for any download-to-edit proposal.
- [ ] Trace remaining launcher/legacy callers and verify machine restoration before retiring compatibility code.

Prior host measurements and firmware-specific receipts are preserved in the [candidate ledger](https://github.com/dannykeat-projects/SEE64YOU/blob/51dde1c/todo.md).
