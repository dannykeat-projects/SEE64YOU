# Development and acceptance

Read [AGENTS.md](../AGENTS.md) and [todo.md](../todo.md); inspect current branch, package dependencies and any unrelated changes before editing. Use a disposable PHP site and backed-up storage. Record the exact source commit, build root, tool versions, checks run, hashes, failures and acceptance scope. An earlier passing run does not certify a new build.

## Checks without publishing credentials

For one offline Editor validation batch, use the pinned cc65 toolchain, VICE and a local ROM directory in WSL or Linux.

~~~sh
python3 tools/run_local_checks.py --rom-dir "$S64_VICE_ROM_DIR" \
  --operation replace_all_sparse --operation undo_insert_midpoint
~~~

The command checks a temporary checkout of HEAD with tracked edits in client, tools, docs and todo.md plus new source and test files. It stops on a failed command. It runs the harness tests, host suite, Editor I/O measurements, forced SD and USB builds, both packaged VICE checks and the requested latency operations. Omit both operation flags to skip latency measurements.

Read `summary.json` in the printed `client/build/local-checks` run directory first. Each stage has a separate log. Keep the tracked patch, any new sources, ten-file inventories and both package directories with the results. The batch leaves the C64 Ultimate alone. Follow the [release handover](C64U-RELEASE-HANDOVER.md) separately for hardware acceptance.

Run `sh tools/validate.sh --host-only` for host checks, including PHP compatibility and disposable loopback protocol tests. Run `sh tools/validate.sh` with pinned cc65 and VICE for the independent package, memory and manifest checks, diagnostic builds and emulator tests. Set `S64_VICE_ROM_DIR` to a directory containing compatible `kernal.rom`, `basic.rom` and `chargen.rom`. Check the output for skipped tools.

Run `python3 tools/test_editor_interactions_vice.py --build-only` to check that the diagnostic fits without VICE or ROMs. Use `--rom-dir LOCAL_ROM_DIRECTORY` instead to check the row painter, clipboard, prompts and editing at full capacity. Add `--sizes 64` for a shorter menu and redraw check.

Shell scripts are checked out with LF endings so Windows/WSL can use these commands directly. Native package/VICE commands below also need no account key. Real standard-server publishing and external-reader acceptance require the dedicated account credential and remain separate gates.

## Source and standard Publisher

From the repository root, with suitable C compiler, cc65, Python 3, PHP 8.1+ and optional VICE/ROMs:

~~~sh
python3 tools/test_8tml.py
python3 tools/test_source_loading.py --output client/build/source-loading.json
python3 tools/test_standard_protocol_vice.py --rom-dir LOCAL_ROM_DIRECTORY
php site/tests/eighttml.php
python3 site/tests/eighttml_http.py
python3 tools/test_publisher_8tml.py
python3 tools/test_storage_paths.py
make -C client independent-package
~~~

`test_source_loading.py` checks 1/16/60 KiB exact normalized source, REU transfer bounds and EOF/capacity/failure handling. Its host counters exclude DOS, overlays, UI and C64 latency. Measure real-C64U end-to-end load time separately before claiming a speed improvement.

`test_8tml.py` also injects REU read failures through validation, streaming output and Save preflight and serialization, checking original disk bytes, closed handles and recovery-deletion refusal. The REU buffer/Editor host tests in `validate.sh` distinguish faults from EOF/not-found and exercise word-delete/cut callers. These are reported-failure tests, not silent DMA-corruption detection.

`validate.sh` runs the clipboard, viewport and edit-failure tests with both the standard REU build flags and the independent Editor flag used in the package. The viewport test recounts logical line and column and checks cursor placement for wrapped and horizontal views. The fault test interrupts formatting, Find/Replace and Replace All, then checks surviving text, unsaved state, selection and undo history.

For a performance comparison, run `python3 tools/test_editor_performance.py --output client/build/editor-audit/profile.json` from each checkout with the same host compiler (`--cc` selects it). Save a distinct report for each revision and retain its source and header hashes. Compare matching fixture sizes and operations. Use `write_wire` for the current Save codec path and `save_preflight_and_write` for older builds that called validation separately. Host REU counters exclude DOS, overlays and rendering.

`python3 tools/test_editor_latency_vice.py --rom-dir LOCAL_ROM_DIRECTORY` measures direct Editor operations on an emulated PAL C64 with a 16 MiB REU. Use `--operation read_wire` for the Open codec, `--operation write_wire` for the Save codec, or `--operation replace_all_sparse` for a growing substitution across the document. These measurements exclude DOS and redraw. Sparse Replace All on older builds may require a longer `--case-timeout` in host seconds. Use the [release handover](C64U-RELEASE-HANDOVER.md) for input-to-screen measurements on the physical C64 Ultimate.

Optional `--reference-tools PATH` in the 8TML scripts invokes the externally supplied 8TML 1 draft validator; it is not bundled pending licensing. Optional `--rom-dir PATH` enables cc65/PETSCII and VICE checks where supported. The legacy Publisher host test uses isolated PHP and remains a regression check for retained code. Standard transport tests and native protocol VICE tests exercise the replacement separately; neither proves real C64U networking or publisher UI. Validate strict source bytes, preserved unknown markup, JSON escaping, size bounds, authentication/replay, failed write/rename, collision refusal, draft privacy, state and identity handling.

For related regressions and packaging, when relevant:

~~~sh
php site/tests/run.php
php site/tests/themes.php
sh site/tests/http.sh
python3 tools/test_independent_programs_vice.py --rom-dir LOCAL_ROM_DIRECTORY
python3 tools/test_settings_store_vice.py --rom-dir LOCAL_ROM_DIRECTORY
python3 tools/test_basic_return_vice.py --rom-dir LOCAL_ROM_DIRECTORY
sh tools/validate.sh
~~~

Run `make -C client independent-editor-overlay-fit` to check the Editor PRG, overlay sizes, resident reserve and Editor manifest. Run `make -C client independent-package` for the complete ten-file package and the launcher and Publisher fit checks. Record which targets passed when the validation matrix also exercises legacy targets.

To test an alternate root, force a full build, then check manifests and embedded paths:

~~~sh
make -B -C client STORAGE_ROOT=/Usb0/ independent-package
~~~

Use the actual mount name and trailing slash. USB tests do not establish USB-only operation simply because the package builds.

## Real C64 Ultimate acceptance (authorization required)

Hardware checks must be bounded and reversible. Verify clean idle BASIC, Command Interface, 16 MiB REU, expected storage root and absence of test fixture names. Capture original app-folder bytes/hashes, configuration, drives, DOS paths, IRQ/live turbo/colours and BASIC context. Do not execute a package if uploaded bytes differ from the build.

The disposable automated Editor/storage gate is:

~~~sh
python3 tools/test_8tml_c64u.py --host C64U_IP --output client/build/NEW-RECEIPT --reference-tools PATH
~~~

For focused native storage checks, add `--storage-only`; this retains package readback, app-folder backup and DOS/machine restoration but skips shipping Editor UI acceptance. Add `--source-benchmark` to check exact 1/16/60 KiB open/save/reopen sources and record native `clock()` ticks plus `CLOCKS_PER_SEC`. Those timings include source codec and DOS work, exclude shipping UI/startup, and do not establish a speedup without a comparable baseline. The extra timing scratch is captured and restored. Transient screen-monitor GET failures retry only within the selected wait deadline; writes are never replayed. Native-only receipts cannot substitute for shipping Editor UI acceptance in the release packager.

Add `--status-check` with `--storage-only` to verify that the shipping Editor restores the line and column labels after a transient message. The harness checks arrow movement, typing and exact Save As output with a disposable document.

Use a matching `--package-dir`/`--storage-root` where needed. It stages and verifies a complete package, tests Editor create/save/recovery and a native local source/storage/fault probe, then restores original files and machine state. Check the receipt rather than inferring restoration. Remote key injection is **not** physical keyboard evidence; private receipts and storage backups must not be committed.

Add `--multiformat` for native real-DOS 8SS/text New/Open/Save As, empty files, exact suffixes, CRLF normalization, invalid bytes/header, 8SS rename rollback, `.tmp`/`.bak` collision/recovery and format-specific snapshots. Full mode also exercises the shipping Editor's 8SS/text/empty recovery, type label and exit/Save As, comparing exact file bytes. All three snapshot names are backed up and restored. These checks do not certify modifier-driven shipping New/Open or physical keyboard input. The original 1.1.0 firmware lacked `machine:input`; firmware 1.2.1 supports REST keyboard/joystick injection and network-controlled mouse input. The separate VICE interaction diagnostic covers all three numbered New choices, Cancel and type labels through production UI functions, not the shipping launcher lifecycle.

On firmware 1.2.1, add `--publisher-mouse` to a full SD run to use the REST input API with the shipping Publisher. It opens the local picker, clicks Back, detaches the injected mouse and checks the original files. Start with idle inputs, Mouse mode, sensitivity 8 and acceleration Off. The harness leaves these settings as found. Physical mouse and keyboard feel require hands-on checks.

The clean-exit colour check records the observed palette before cleanup reapplies captured colours. VICE also verifies screen colour RAM. Keep the exact package hashes and complete restoration receipt with each hardware run.

Diagnostic PRGs use content-derived 8.3 names: this avoids reusing a prior diagnostic pathname whose first sector was returned stale on tested firmware. Every uploaded file still requires byte-exact readback before execution; a mismatch aborts without replaying the write. Keep the failed receipt and compare the captured bytes before starting another test session.

Use `--multiformat --recovery-only` to isolate shipping snapshot recovery/exit/Save As while retaining the same backup, context and restoration checks. This partial mode, native-only mode and any failed run are rejected as release acceptance evidence by the packager. The packager accepts a content-named diagnostic only when its name matches its recorded SHA-256 prefix; unexpected inventory remains an error.

Ordinary source fixtures use `docs/`; recovery stays at the root. The full gate also checks Publisher refusal when `docs/` is absent, numbered/typed local selection and cancellation without changing app files. It removes only a test-created empty `docs/` after restoration, preserving existing directories. Read-only REST monitoring retries are bounded; writes are never replayed. Publisher network/pending-message and physical-input acceptance remain separate.

Before release acceptance, perform these additional checks and mark each **passed, failed, blocked or unverified**:

1. Physical C64, intended USB keyboard and mouse on the chosen firmware (include 1.2.1): record mouse mode/sensitivity; check pointer click, fast and reverse drag, wheel/viewport scrolling and middle insertion in populated documents. Then use New for 8TML, 8SS and plain text; Cancel must preserve the current file. Exercise exact-name Open, Save, Save As (default suffix and explicit `.md`), overwrite No/Yes on disposable copies, undo/redo, help/menu/exit and cursor/selection. Verify 8TML formatting is blocked in 8SS/text. Modifier-driven shipping New/Open and overwrite prompts need their own observed evidence.
2. Power off and cold restart; reopen saved 8TML, 8SS, empty text and `.md` byte-exact, validate 8TML header/body, and distinguish existing recovery from unsaved edits.
3. Safely simulate permitted interruption/failed writes on disposable data; preserve existing files and recoverable temporaries.
4. Import a standard key in Settings, save/relaunch, then test Publisher status/list/create/explicit-replace/error/cancel against a disposable standard endpoint. Compare the received source and signature; never retry an uncertain write. Independent-server acceptance is a separate gate.
5. Verify complete cleanup, original configuration/files, DOS contexts, live machine settings and responsive BASIC numeric and string commands.
6. Upload through a real independent implementation and verify the reported URL and relative links in an **external compatible browser**. Mark this blocked if no independent endpoint is available.
7. Investigate USB transfer/readback integrity before any USB program execution; SD testing alone does not prove USB acceptance.

**Remaining gates:** see [todo](../todo.md) for current hardware and release acceptance status. Host, VICE and REST-assisted checks do not establish physical-input, cold-power, USB-only or full independent-server interoperability. Do not merge/deploy changes requiring unresolved gates until appropriately validated.

The hardware harness accepts `--startup-timeout SECONDS` (15..1800; default 70) for module preload/verification. With Turbo Control Off, verification runs at base speed and can exceed the default. Temporary enabling of C64U Turbo Registers must capture the original setting durably before applying it, then restore/verify it and mark the capture CLEAN after the program has returned safely to BASIC. Do not reset an active verification as a test shortcut.

Use `--settings-only` for bounded standard key import/persistence acceptance with the public vector credential. It checks secret redaction, explicit consent, save/relaunch, invalid-input preservation and cancelled replacement, then restores the backed-up files and machine baseline. It does not authenticate to a real account or prove publishing/network interoperability.

For the retained Publisher compatibility layout, `make -C client publisher-overlay-fit` checks its three overlay slots, exact assets and resident headroom. `python3 tools/test_code_overlay_vice.py --rom-dir LOCAL_ROM_DIRECTORY` exercises generated entries and return bridges with synthetic modules. Neither check certifies runtime transitions on C64U.

Before a LAN fixture test, inspect inbound rules for the exact server executable as well as the listener address/port. An explicit Windows Block rule takes precedence over an Allow rule; a local loopback success does not establish C64U reachability. Do not disable existing firewall or VPN protections as a test shortcut. Arrange a temporary administrator-managed exception scoped to the C64U address, fixture executable and test port, then restore the original policy after testing. A TCP-open timeout before HTTP is a reachability failure, not evidence of a signing or reply-parser defect.

For Publisher failure acceptance on 1.2.1, test the existing Network `$03` transport against a disposable endpoint: failed connect, reconnect/status, cancelled and uncertain writes, and socket cleanup. Verify no write is retried after uncertainty. HTTP `$06` capability detection/read-only diagnostics are optional and do not satisfy the `$03` publishing gate or justify a transport rewrite.

For a read-only network gate, compile `client/diagnostics/standard_network_probe.c` with `S64_STANDARD_STATUS_ONLY=1` and `S64_STANDARD_TEST_URL` set to the standard endpoint, then use `tools/test_standard_network_c64u.py --status-only` with that PRG. This mode performs status only and requires no real key. The harness reapplies captured BASIC colours after REST loading (which resets the machine), and snapshots `configs/*` values rather than just the configuration-category list.

A 16,385-byte Publisher source load measured 91.87 seconds with Turbo Control Off. For boundary-size hardware cases allow a bounded 300-second load wait; a 70-second wait can expire while valid I/O is still active. Preserve the failed receipt, wait for safe return and restore the captured baseline; do not reset or change acceleration while a program is active.
