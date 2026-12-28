#!/usr/bin/env python3
"""REST-assisted 8TML Editor/real-DOS acceptance on an idle C64U.

Requires explicit hardware/file-write authorization and an empty BASIC session.
Backs up the entire app folder; never resets hardware or tests power loss.
Receipt backups can contain private configuration. Keep them outside Git.
"""
import argparse
import ftplib
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
FILES = {"SEE64YOU.PRG", "S64EDIT.PRG", "S64PUB.PRG", "S64CFG.PRG",
         "SYSTEM/S64FILE.BIN", "SYSTEM/S64MODEL.BIN", "SYSTEM/S64PREP.BIN",
         "SYSTEM/S64RUN.BIN", "SYSTEM/S64MODULE.MNF", "SYSTEM/S64OVL.MNF"}
EMPTY = b"---\n8tml: 1\ntitle: Untitled\n---\n"
LARGE_HEADER = b"---\n8tml: 1\ntitle: Maximum source\n---\n"
LARGE = LARGE_HEADER + (b"0123456789012345678901234567890123456789\n" * 1536)[:61440 - len(LARGE_HEADER)]
SOURCE = (b"---\r\n8tml: 1\r\ntitle: Hardware source\r\nX-Future:  Keep : CASE  \r\n"
          b"# preserve this comment\r\n---\r\n<unknown>Literal text</unknown>\r\n"
          b":::future data\r\nopaque\ttext\r\n:::\r\n")
RECOVERY_NAMES = ("SEE64YOU.REC", "SEE64YOU.8SS.REC", "SEE64YOU.TXT.REC")
STYLE = b"# Literal 8SS fixture\ntext: lightgrey\nbg: black\nc64.border: blue\nh1: white reverse\nfuture: Keep CASE\n"
TEXT = b"# Notes\nPlain text, no 8TML header.\n"
MULTIFORMAT_INPUTS = {"M8STYLE.8ss": STYLE, "M8NOTES.md": TEXT.replace(b"\n", b"\r\n"),
                     "M8RAW": b"Extensionless text\n", "M8UPPER.8SS": STYLE,
                     "M8PART.8ss.tmp": STYLE, "M8BIN.txt": b"bad\x80input",
                     "M8BAD.8tml": b"Missing header\n"}
MULTIFORMAT_OUTPUTS = {"M8NEWSS.8ss", "M8COPY.8ss", "M8COPY.8ss.tmp", "M8COPY.8ss.bak",
                       "M8RECOVER.8ss", "M8NEWTXT.txt", "M8OUT.md", "M8RAWOUT.txt",
                       "M8INVALID.8tml", "M8UISTYLE.8ss", "M8UITEXT.txt", "M8UIMD.md", "M8UIZERO.txt"}
REPLACE_CASES = {
    "M8RONE": (b"alpha qq omega qq", b"R", 1),
    "M8RSPARSE": ((b"z" * 127 + b"qq" + b"az" * 64) * 16, b"A", 16),
    "M8RDENSE": (b"qq" * 1024, b"A", 1024),
}


def native(text):
    return bytes(c - 32 if 97 <= c <= 122 else c + 128 if 65 <= c <= 90 else c
                 for c in text.encode("ascii"))


def storage_root(text):
    if not re.fullmatch(r"/[A-Za-z0-9][A-Za-z0-9_-]*/", text):
        raise argparse.ArgumentTypeError("Use one absolute volume with a trailing slash, e.g. /sd/ or /USB1/")
    return text


def build_probe(out, selected_root, large_source=False, source_benchmark=False, multiformat=False):
    sources = ["diagnostics/8tml_storage_probe.c", "src/buffer_reu.c", "src/document.c",
               "src/charset.c", "src/storage/local.c", "src/platform/dos.c", "src/platform/uci.c",
               "src/platform/reu.c", "src/platform/reu_dma.s", "src/platform/basic_workspace_reset.s"]
    objects = []
    for index, source in enumerate(sources):
        obj = out / f"probe-{index}.o"
        flags = ["-DS64_STORAGE_MAX_SOURCE_PROBE=1"] if large_source else []
        if source_benchmark:
            flags.append("-DS64_STORAGE_SOURCE_BENCHMARK=1")
        if multiformat:
            flags.append("-DS64_MULTIFORMAT_STORAGE_PROBE=1")
        subprocess.run(["cl65", "-t", "c64", "-Os", *flags, "-I", str(ROOT / "client/src"),
                        "-DS64_REU_BUFFER=1", "-DS64_NATIVE_PETSCII=1", "-DS64_INDEPENDENT_EDITOR=1",
                        '-DS64_STORAGE_ROOT_DIRECTORY="' + selected_root + '"',
                        "-c", "-o", str(obj), str(ROOT / "client" / source)], check=True)
        objects.append(str(obj))
    prg = out / "T8PROBE.PRG"
    subprocess.run(["cl65", "-t", "c64", "-m", str(out / "probe.map"), "-o", str(prg), *objects], check=True)
    subprocess.run(["python3", str(ROOT / "tools/check_memory_headroom.py"), str(out / "probe.map"),
                    "--label", "8tml-storage-probe", "--stack-base", "0xC000", "--min-headroom", "1024"], check=True)
    return prg.read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--reference-tools", type=Path, help="Optional external specs/tools directory")
    parser.add_argument("--storage-root", type=storage_root, default="/sd/")
    parser.add_argument("--large-source", action="store_true",
                        help="Also test maximum-size native DOS source; may take tens of minutes at base speed")
    parser.add_argument("--package-dir", type=Path, default=ROOT / "client/build/independent-package/SEE64YOU")
    parser.add_argument("--startup-timeout", type=int, default=70,
                        help="Seconds allowed for module preload/verification (15..1800)")
    parser.add_argument("--settings-only", action="store_true",
                        help="Test standard key import/persistence instead of Editor editing")
    parser.add_argument("--storage-only", action="store_true",
                        help="Run native DOS/source checks without shipping Editor UI runs")
    parser.add_argument("--source-benchmark", action="store_true",
                        help="With --storage-only, time 1/16/60 KiB native DOS open/save/reopen")
    parser.add_argument("--status-check", action="store_true",
                        help="With --storage-only, also verify status redraw and exact Save As in the shipping Editor")
    parser.add_argument("--multiformat", action="store_true",
                        help="Also test native 8SS/text storage and shipping recovery/Save As; not physical keys")
    parser.add_argument("--recovery-only", action="store_true",
                        help="With --multiformat, isolate shipping recovery/Save As with full restoration")
    parser.add_argument("--replace-check", action="store_true",
                        help="With --multiformat, verify Replace and sparse/dense Replace All through Save As")
    parser.add_argument("--publisher-mouse", action="store_true",
                        help="Use firmware REST mouse input to open and leave the local picker")
    parser.add_argument("--publisher-acceptance", action="store_true",
                        help="Publish disposable 8SS/TXT sources through the existing dedicated t8wn.com key")
    parser.add_argument("--keep-package", action="store_true",
                        help="Explicit installation: retain the verified candidate, preserving other files and machine state")
    args = parser.parse_args()
    if args.storage_only and args.settings_only:
        parser.error("--storage-only and --settings-only are mutually exclusive")
    if args.replace_check and (not args.multiformat or args.storage_only or args.settings_only):
        parser.error("--replace-check requires --multiformat without --storage-only/--settings-only")
    if args.multiformat and args.settings_only:
        parser.error("--multiformat and --settings-only are mutually exclusive")
    if args.recovery_only and (not args.multiformat or args.storage_only or args.settings_only):
        parser.error("--recovery-only requires --multiformat without --storage-only/--settings-only")
    if args.source_benchmark and not args.storage_only:
        parser.error("--source-benchmark requires --storage-only")
    if args.status_check and not args.storage_only:
        parser.error("--status-check requires --storage-only")
    if (args.publisher_acceptance or args.publisher_mouse) and (args.storage_only or args.settings_only or args.recovery_only):
        parser.error("Publisher checks require a full shipping acceptance run")
    if not 15 <= args.startup_timeout <= 1800:
        parser.error("--startup-timeout must be between 15 and 1800 seconds")
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    package = args.package_dir.resolve()
    volume = args.storage_root.rstrip("/")
    folder = args.storage_root + "SEE64YOU"
    package_files = {p.relative_to(package).as_posix(): p for p in package.rglob("*") if p.is_file()}
    assert set(package_files) == FILES and (package / "SYSTEM").is_dir()
    assert not any(p.is_symlink() for p in package.rglob("*"))
    subprocess.run(["python3", str(ROOT / "tools/generate_module_manifest.py"),
                    str(package), "--validate", str(package / "SYSTEM/S64MODULE.MNF")], check=True)
    subprocess.run(["python3", str(ROOT / "tools/generate_code_asset_manifest.py"),
                    str(package / "SYSTEM"), "--root", str(package / "S64EDIT.PRG"),
                    "--validate", str(package / "SYSTEM/S64OVL.MNF")], check=True)
    candidate = {name: p.read_bytes() for name, p in package_files.items()}
    assert native(folder + "/") + b"\0" in candidate["SEE64YOU.PRG"], \
        "Launcher storage root differs from requested test volume"
    probe = build_probe(out, args.storage_root, args.large_source, args.source_benchmark, args.multiformat)
    # A reused diagnostic pathname returned the prior probe's first sector on
    # tested firmware. Give different bytes a different 8.3 name; still require
    # exact readback and abort on any mismatch, without replaying the write.
    probe_name = "P" + hashlib.sha256(probe).hexdigest()[:7].upper() + ".PRG"
    candidate[probe_name] = probe
    state = {"commit": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
             "active": False, "restored": False, "tests": [], "input": "REST keyboard-buffer injection",
             "physical_keyboard": False, "cold_power_cycle": False,
             "storage_only": args.storage_only, "source_benchmark": args.source_benchmark,
             "multiformat": args.multiformat,
             "recovery_only": args.recovery_only,
             "replace_check": args.replace_check,
             "probe_name": probe_name,
             "shipping_editor_UI_tested": not args.storage_only and not args.settings_only,
             "storage_root": args.storage_root, "folder": folder, "created_folder": False,
             "test_source_sha256": {name: hashlib.sha256((ROOT / name).read_bytes()).hexdigest()
                 for name in ("client/diagnostics/8tml_storage_probe.c", "tools/test_8tml_c64u.py",
                              "tools/publisher_c64u_acceptance.py")},
             "package_sha256": {n: hashlib.sha256(b).hexdigest() for n, b in candidate.items()}}

    def save():
        (out / "state.json").write_text(json.dumps(state, indent=2))

    def mark(test):
        state["tests"].append(test)
        save()
        print("PASS " + test, flush=True)

    def api(path, method="GET", **query):
        url = "http://" + args.host + "/v1/" + path
        if query:
            url += "?" + urllib.parse.urlencode(query)
        for attempt in range(3 if method == "GET" else 1):
            try:
                with urllib.request.urlopen(urllib.request.Request(url, method=method), timeout=12) as reply:
                    return reply.read()
            except (TimeoutError, urllib.error.URLError) as error:
                if method != "GET" or attempt == 2 or isinstance(error, urllib.error.HTTPError):
                    raise
                state.setdefault("api_read_retries", []).append({"path": path, "error": repr(error)})
                save()
                time.sleep(.5)

    def mem(address, length):
        return api("machine:readmem", address=f"{address:04X}", length=length)

    def screen(label):
        data = mem(0x400, 1000)
        text = "\n".join("".join(chr((v & 127) + 64 if (v & 127) < 32 else v & 127)
                                 for v in data[i:i + 40]) for i in range(0, 1000, 40))
        (out / (label + ".txt")).write_text(text)
        return text

    def keys(data):
        for start in range(0, len(data), 8):
            deadline = time.monotonic() + 10
            while mem(0xc6, 1) != b"\0":
                if time.monotonic() > deadline:
                    raise RuntimeError("Keyboard buffer busy")
                time.sleep(.05)
            chunk = data[start:start + 8]
            api("machine:writemem", "PUT", address="0277", data=chunk.hex())
            api("machine:writemem", "PUT", address="00C6", data=bytes([len(chunk)]).hex())
            time.sleep(.25)

    def wait(expected, label, timeout=70):
        deadline = time.monotonic() + timeout
        text = "No screen read completed"
        while time.monotonic() < deadline:
            try:
                text = screen(label)
            except (TimeoutError, urllib.error.URLError) as error:
                # A busy device can miss a monitoring GET while native DOS work
                # continues. Retry reads within the original bound, never writes.
                state.setdefault("monitor_read_errors", []).append(
                    {"label": label, "error": repr(error)})
                save()
                time.sleep(2)
                continue
            if expected.upper() in text.upper() and mem(0xc6, 1) == b"\0":
                return text
            if "8TML FAIL" in text:
                raise AssertionError(text)
            time.sleep(5 if args.storage_only else .25)
        raise AssertionError(f"{label}: missing {expected!r}; {text}")

    def basic(label, timeout=70):
        wait("READY.", label, timeout=timeout)
        state["active"] = False
        save()
        keys(b"\x93PRINT 6*7\r")
        assert re.search(r"(?:^|\n)\s*42\s*(?:\n|$)", wait("READY.", label + "-number"))
        keys(b'\x93PRINT"OK"\r')
        assert re.search(r"(?:^|\n)OK\s*(?:\n|$)", wait("READY.", label + "-string"))

    def live(address):
        assert not state["active"]
        keys(f"POKE827,PEEK({address})\r".encode("ascii"))
        wait("READY.", "live-register")
        return mem(827, 1)[0]

    def setlive(address, value):
        assert not state["active"]
        keys(f"POKE{address},{value}\r".encode("ascii"))
        wait("READY.", "set-live")

    save()
    settings = json.loads(api("configs/C64%20and%20Cartridge%20Settings"))[
        "C64 and Cartridge Settings"]
    for name, expected in (("Command Interface", "Enabled"),
                           ("RAM Expansion Unit", "Enabled"), ("REU Size", "16 MB")):
        assert settings.get(name) == expected, \
            f"Enable {name}: {expected} in C64 and Cartridge Settings before testing"
    if args.publisher_mouse:
        # release_all detaches the injected mouse. Take ownership only if the
        # input API starts idle, and leave the user's actual settings alone.
        inputs = json.loads(api("machine:input"))
        assert not inputs["mouse"]["attached"] and not inputs["keyboard"]["inputs"]
        assert not any(port["inputs"] for port in inputs["joysticks"])
        options = json.loads(api("configs/U64%20Specific%20Settings"))["U64 Specific Settings"]
        assert options["Mouse Mode"] == "Mouse" and int(options["Mouse Sensitivity"]) == 8
        assert options["Mouse Acceleration"] == "Off"
    assert "READY." in screen("before") and mem(0xc6, 1) == b"\0", "Need idle BASIC"
    assert mem(int.from_bytes(mem(0x2b, 2), "little"), 2) == b"\0\0", "Existing BASIC program"
    benchmark_before = mem(0xc500, 50) if args.source_benchmark else None
    if benchmark_before is not None:
        (out / "benchmark-scratch-before.bin").write_bytes(benchmark_before)
    scratch = mem(827, 1)
    state["scratch_827"] = scratch.hex()
    save()

    def restore_scratch():
        # live() BASIC PEEKs pass through $033B; a preflight refusal before
        # staging would otherwise leave the last PEEK value in place.
        api("machine:writemem", "PUT", address="033B", data=scratch.hex())
        assert mem(827, 1) == scratch, "Scratch byte restoration differs"

    basic("baseline")
    try:
        prior = live(53297)
        colours = [live(a) for a in (53280, 53281, 646)]
    finally:
        restore_scratch()
    irq = mem(0x314, 2)
    drives = api("drives")
    configs = api("configs/*")
    (out / "info-before.json").write_bytes(api("info"))
    (out / "drives-before.json").write_bytes(drives)
    (out / "configs-before.json").write_bytes(configs)
    state.update(turbo=prior, colours=colours, irq=irq.hex())
    ftp = ftplib.FTP(args.host, timeout=20)
    ftp.login()

    def refresh_ftp():
        nonlocal ftp
        ftp.close()
        ftp = ftplib.FTP(args.host, timeout=20)
        ftp.login()

    empty_fixtures = set()

    def fetch(path):
        buffer = io.BytesIO()
        try:
            ftp.retrbinary("RETR " + path, buffer.write)
        except ftplib.error_perm as error:
            # Zero-byte fixtures: tested-firmware FTP refuses RETR of an
            # empty file. Tolerate 550 only for the exact empty snapshot
            # paths, and only after REST :info confirms size zero.
            if buffer.tell() or not str(error).startswith("550 ") or path not in empty_fixtures:
                raise
            info = json.loads(api("files/" + path.lstrip("/") + ":info"))
            if info["errors"] or info["files"]["size"] != 0:
                raise
        return buffer.getvalue()

    def put(path, data):
        ftp.storbinary("STOR " + path, io.BytesIO(data))
        actual = fetch(path)
        if actual != data:
            (out / "write-mismatch-expected.bin").write_bytes(data)
            (out / "write-mismatch-actual.bin").write_bytes(actual)
            state["write_mismatch"] = {"path": path, "expected_bytes": len(data),
                                       "actual_bytes": len(actual),
                                       "expected_sha256": hashlib.sha256(data).hexdigest(),
                                       "actual_sha256": hashlib.sha256(actual).hexdigest()}
            save()
            raise AssertionError("Storage write/readback mismatch: " + path)

    def inventory(directory):
        files = {}
        for item in ftp.nlst(directory):
            name = item.rstrip("/").rsplit("/", 1)[-1]
            if name in (".", ".."):
                continue
            path = directory + "/" + name
            try:
                ftp.cwd(path)
            except ftplib.error_perm:
                files[path] = fetch(path)
            else:
                files.update(inventory(path))
        return files

    root_names = sorted(ftp.nlst(volume))
    assert not any(p.rstrip("/").rsplit("/", 1)[-1].upper() in
                   ("S64JRN0.DAT", "S64JRN1.DAT", "SEE64YOU.CFG") for p in root_names), "Legacy root state blocks isolation"
    folder_existed = any(path.rstrip("/").rsplit("/", 1)[-1].upper() == "SEE64YOU" for path in root_names)
    originals = inventory(folder) if folder_existed else {}
    state["folder_existed"] = folder_existed
    # The new SYSTEM directory may already contain user files. Never delete
    # a pre-existing directory or an unrecognised file during test cleanup.
    system_dir = folder + "/SYSTEM"
    system_existed = folder_existed and any(
        p.rstrip("/").rsplit("/", 1)[-1].upper() == "SYSTEM" for p in ftp.nlst(folder))
    state["system_existed"] = bool(system_existed)
    state["created_system"] = False
    docs_dir = folder + "/docs"
    docs_existed = folder_existed and any(
        p.rstrip("/").rsplit("/", 1)[-1].lower() == "docs" for p in ftp.nlst(folder))
    state["docs_existed"] = bool(docs_existed)
    state["created_docs"] = False
    protected_sd = None
    protected_sd_roots = None
    protected_sd_folder_existed = False
    if args.storage_root.lower() != "/sd/":
        volumes = ftp.nlst("/")
        if any(path.rstrip("/").rsplit("/", 1)[-1].lower() == "sd" for path in volumes):
            protected_sd_roots = sorted(ftp.nlst("/sd"))
            protected_sd_folder_existed = any(
                path.rstrip("/").rsplit("/", 1)[-1].upper() == "SEE64YOU" for path in protected_sd_roots)
            if protected_sd_folder_existed:
                protected_sd = inventory("/sd/SEE64YOU")
            else:
                protected_sd = {}
            state["protected_sd_sha256"] = {path: hashlib.sha256(data).hexdigest()
                                             for path, data in protected_sd.items()}
    reserved = set(candidate) | {"T8LARGE.8tml", "T8MAXCOPY.8tml", "T8EDIT.8tml", "T8EDIT2.8tml", "T8EMPTY.8tml", "T8IN.8tml",
                "T8BAD.8tml", "T8COPY.8tml", "T8COPY.8tml.tmp", "T8RECOVER.8tml",
                "x" * 28 + ".8tml"}
    benchmark_sources = {}
    if args.publisher_acceptance:
        from publisher_c64u_acceptance import FIXTURE_NAMES
        reserved.update(FIXTURE_NAMES)
    if args.multiformat:
        reserved.update(MULTIFORMAT_INPUTS)
        reserved.update(MULTIFORMAT_OUTPUTS)
    if args.replace_check:
        reserved.update(name + ".txt" for name in REPLACE_CASES)
    if args.source_benchmark:
        for label, size in (("1", 1024), ("16", 16384), ("60", 61440)):
            source = LARGE_HEADER + (b"0123456789012345678901234567890123456789\n" * 1536)[:size - len(LARGE_HEADER)]
            benchmark_sources[label] = source
            reserved.update(("T8LOAD" + label + ".8tml", "T8SAVE" + label + ".8tml"))
    if args.settings_only:
        reserved.add("8TML.KEY")
    if args.status_check:
        reserved.add("T8STATUS.8tml")
    fixture_names = {n.upper() for n in reserved - FILES}
    fixture_names.update(n + ".TMP" for n in tuple(fixture_names))
    fixture_names.update((n + ".BAK").upper() for n in reserved)
    assert not any(path.rsplit("/", 1)[-1].upper() in fixture_names
                   for path in originals), "Disposable fixture names already exist"
    state["originals"] = {}
    for index, (path, data) in enumerate(originals.items()):
        backup = f"original-{index}.bin"
        (out / backup).write_bytes(data)
        assert (out / backup).read_bytes() == data
        state["originals"][path] = {"backup": backup, "sha256": hashlib.sha256(data).hexdigest()}
    mark("complete-app-folder-backup")

    def launch(name, prompt):
        basic("before-" + name)
        entry = re.search(b"\x9e([0-9]+)\x00", candidate[name][2:34])
        assert entry, "Missing BASIC SYS entry"
        api("runners:load_prg", "PUT", file=folder + "/" + name)
        time.sleep(.6)
        setlive(53297, prior)
        # REST load_prg resets BASIC colours before entering the application.
        for address, value in zip((53280, 53281, 646), colours):
            setlive(address, value)
        state["active"] = True
        save()
        keys(b"SYS" + entry.group(1) + b"\r")
        wait(prompt, "start-" + name, timeout=args.startup_timeout)

    def exitcheck(label, timeout=70):
        basic(label, timeout=timeout)
        if label == "clean-confirmed-exit":
            if mem(0x2b, 4) == b"\x01\x08\x03\x08":
                assert mem(0x0801, 2) == b"\0\0", \
                    "Empty BASIC workspace still contains an application line link"
                mark("editor-empty-basic-program-link")
            observed = [live(a) & 15 for a in (53280, 53281, 646)]
            state["editor_exit_colours"] = observed
            save()
            assert observed == [value & 15 for value in colours], "Editor exit did not restore colours"
        assert live(53297) == prior and mem(0x314, 2) == irq and api("drives") == drives
        ticks = mem(0xa0, 3)
        time.sleep(.2)
        assert mem(0xa0, 3) != ticks
        mark(label + "-BASIC-IRQ-drives-clock-turbo")

    def save_exit(basename):
        keys(b"\x03")
        wait("S SAVE  D DISCARD", basename + "-save-choice")
        keys(b"S")
        wait("Save as:", basename + "-save-prompt")
        keys(native(basename) + b"\r")
        # A large shipping save can outlast the default screen wait; give the
        # Editor time to reach BASIC before cleanup inspects the machine.
        exitcheck(basename + "-exit", timeout=300)

    def ensure_docs():
        # Let the first shipping Editor save exercise missing-directory creation.
        # Native-only fixtures need their input directory before FTP staging.
        if not any(p.rstrip("/").rsplit("/", 1)[-1].lower() == "docs"
                   for p in ftp.nlst(folder)):
            ftp.mkd(docs_dir)
        if not docs_existed:
            state["created_docs"] = True
            save()

    try:
        state["staged"] = True
        save()
        if not folder_existed:
            assert sorted(ftp.nlst(volume)) == root_names, "Target volume changed before staging"
            ftp.mkd(folder)
            state["created_folder"] = True
            save()
        if not system_existed:
            ftp.mkd(system_dir)
            state["created_system"] = True
            save()
        for name, data in candidate.items():
            put(folder + "/" + name, data)
        if not args.storage_only or args.multiformat or args.status_check:
            for path in originals:
                if path.rsplit("/", 1)[-1].upper() in RECOVERY_NAMES + tuple(n + ".TMP" for n in RECOVERY_NAMES):
                    ftp.delete(path)
        mark("candidate-package-readback")
        launch(probe_name, "C CAPTURE T TEST R RESTORE")
        keys(b"C")
        wait("DOS CONTEXT CAPTURED", "dos-context-captured")
        exitcheck("context-capture-exit")
        context_before = mem(0xc000, 1024)
        (out / "dos-context-before.bin").write_bytes(context_before)
        state["dos_context_captured"] = True
        save()
        if args.settings_only:
            # Public vector credential only, never a user's publishing key.
            key_hex = b"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
            endpoint = b"http://127.0.0.1:8767/publish"
            key_file = b"8tml-publish: 1\r\nurl: " + endpoint + b"\r\nid: test-1\r\nkey: " + key_hex + b"\r\n"
            key_path = folder + "/8TML.KEY"
            def hidden_key(label):
                text = screen(label).replace("\n", "").upper()
                assert key_hex.decode().upper() not in text, "Secret was displayed"
            put(key_path, key_file)
            launch("S64CFG.PRG", "SEE64YOU PUBLISHING SETTINGS")
            keys(b"1")
            wait("Imported; HTTP allowed; 5 to save", "settings-imported")
            wait("KEY ID: TEST-1", "settings-imported-id")
            wait("UNENCRYPTED HTTP: ALLOWED", "settings-import-default-http")
            hidden_key("settings-secret-redacted")
            keys(b"2")
            wait("UNENCRYPTED HTTP: BLOCKED", "settings-http-blocked")
            keys(b"2")
            wait("ALLOW UNENCRYPTED HTTP? Y/N", "settings-http-consent")
            keys(b"Y")
            wait("Plain HTTP allowed; S to save", "settings-http-allowed")
            keys(b"5")
            exitcheck("settings-save-exit")
            stored = fetch(folder + "/SEE64YOU.CFG")
            assert native("test-1") in stored and native(endpoint.decode()) in stored
            assert native(key_hex.decode()) in stored
            mark("standard-settings-CRLF-import-redaction-consent-and-durable-save")
            launch("S64CFG.PRG", "SEE64YOU PUBLISHING SETTINGS")
            wait("KEY ID: TEST-1", "settings-persisted-id")
            wait("UNENCRYPTED HTTP: ALLOWED", "settings-persisted-consent")
            hidden_key("settings-reloaded-secret-redacted")
            put(key_path, b"8tml-publish: 1\nurl: http://invalid/\nid: test-2\nkey: invalid\n")
            keys(b"1")
            wait("Standard key file invalid; unchanged", "settings-invalid-import")
            wait("KEY ID: TEST-1", "settings-invalid-retained-id")
            keys(b"5")
            exitcheck("settings-invalid-save-exit")
            assert fetch(folder + "/SEE64YOU.CFG") == stored
            mark("standard-settings-relaunch-and-invalid-import-preserve-exact-record")
            launch("S64CFG.PRG", "SEE64YOU PUBLISHING SETTINGS")
            put(key_path, key_file.replace(b"id: test-1", b"id: test-2"))
            keys(b"1")
            wait("KEY ID: TEST-2", "settings-replacement-import")
            wait("UNENCRYPTED HTTP: ALLOWED", "settings-replacement-default-http")
            hidden_key("settings-replacement-secret-redacted")
            keys(b"0")
            exitcheck("settings-cancel-replacement-exit")
            assert fetch(folder + "/SEE64YOU.CFG") == stored
            mark("standard-settings-key-replacement-default-http-and-numbered-cancel-preserves-disk")
        elif not args.storage_only and not args.recovery_only:
            if not docs_existed:
                launch("S64PUB.PRG", "[0] EXIT TO BASIC")
                keys(b"1")
                wait("docs/ missing; save in Editor first", "publisher-missing-docs")
                assert not any(p.rstrip("/").rsplit("/", 1)[-1].lower() == "docs"
                               for p in ftp.nlst(folder)), "Publisher created docs"
                keys(b"0")
                exitcheck("publisher-missing-docs-exit")
                mark("shipping-publisher-missing-docs-refusal-without-creation")
            launch("SEE64YOU.PRG", "FILE EDIT SEARCH FORMAT")
            assert "PUB" not in screen("editor-header")[:40], "Independent Editor still exposes PUB"
            keys(b"\x8c")  # Native F8.
            wait("PRESS ANY KEY/CLICK/FIRE TO RETURN", "editor-help")
            assert "PUBLISHER" not in screen("editor-help-commands")
            keys(b"\r")
            wait("FILE EDIT SEARCH FORMAT", "editor-help-dismissed")
            assert all((value & 127) == 32 for value in mem(0x400 + 6 * 40, 18 * 40)), \
                "Help text remains below the short document"
            mark("shipping-editor-help-dismissal-clears-unused-rows-no-PUB")
            keys(b"\x03")
            wait("Exit to BASIC? Y/N", "clean-exit-confirmation")
            assert "FILE EDIT SEARCH FORMAT" in screen("clean-exit-still-editor")
            keys(b"N")
            wait("FILE EDIT SEARCH FORMAT", "clean-exit-no")
            keys(b"\x03")
            wait("Exit to BASIC? Y/N", "clean-exit-confirmation-again")
            keys(b"\x03")
            wait("FILE EDIT SEARCH FORMAT", "clean-exit-stop-cancel")
            keys(b"\x03")
            wait("Exit to BASIC? Y/N", "clean-exit-confirmation-yes")
            keys(b"Y")
            exitcheck("clean-confirmed-exit")
            mark("shipping-editor-clean-exit-requires-yes-N-and-STOP-cancel")
            launch("SEE64YOU.PRG", "FILE EDIT SEARCH FORMAT")
            keys(native("Hardware 8TML.") + b"\r")
            first_input = wait("Ln 00006 Col 00001", "editor-clipboard-source").splitlines()
            assert first_input[1].strip() == "---" and first_input[5].strip() == "HARDWARE 8TML."
            mark("shipping-editor-first-body-line-preserves-header-and-cursor-position")
            # Native function keys exercise the shipped input/UI path. Keep the
            # expected source unchanged so the later disk comparison detects ghosts.
            keys(b"\x91\x85" + b"\x1d" * 8 + b"\x86")
            wait("HARDWARE 8TML.", "editor-copied-selection")
            keys(b"\x8c")
            wait("PRESS ANY KEY/CLICK/FIRE TO RETURN", "editor-help-with-selection")
            # Help intentionally flushes queued dismissal input; wait before Cut.
            keys(b"\r")
            wait("\nHARDWARE 8TML.", "editor-selection-help-dismissed")
            keys(b"\x87")
            cut_screen = wait("\n 8TML.", "editor-cut-selection")
            assert "HARDWARE" not in cut_screen
            keys(b"\x88")
            wait("HARDWARE 8TML.", "editor-pasted-selection")
            keys(b"\x85" + b"\x9d" * 8 + b"\x88")
            wait("HARDWARE 8TML.", "editor-paste-replaces-selection")
            keys(b"\x8c")
            wait("PRESS ANY KEY/CLICK/FIRE TO RETURN", "editor-help-after-paste")
            keys(b"\r")
            wait("HARDWARE 8TML.", "editor-help-after-paste-dismissed")
            assert all((value & 127) == 32 for value in mem(0x400 + 7 * 40, 17 * 40)), \
                "Overlay text remains below the edited document"
            mark("shipping-editor-function-key-selection-copy-help-cut-paste-replacement-exact-source")
            # Longer than the retired 30-second autosave interval: editing/idle
            # must not create a background recovery file.
            deadline = time.monotonic() + 35
            while time.monotonic() < deadline:
                assert not any(path.rsplit("/", 1)[-1].upper() == "SEE64YOU.REC"
                               for path in ftp.nlst(folder)), "Unexpected background autosave"
                time.sleep(1)
            mark("shipping-editor-no-background-autosave-after-35-seconds")
            keys(b"\x11")  # Cursor down to the empty second body line.
            wait("Ln 00006 Col 00001", "editor-queued-input-start")
            queued_lines = [f"Queue item {index:02d} reaches the next wrapped row."
                            for index in range(1, 18)]
            keys(b"".join(native(line) + b"\r" for line in queued_lines))
            # Share one FIFO load among ordinary text, Delete and Return.
            keys(native("DONE?") + b"\x14\r")
            queued_screen = wait("Ln 00024 Col 00001", "editor-queued-input-complete")
            assert any(line.strip() == "DONE" for line in queued_screen.splitlines())
            queued_source = ("\n".join(queued_lines) + "\nDONE\n").encode("ascii")
            save_exit("T8EDIT")
            saved = fetch(docs_dir + "/T8EDIT.8tml")
            assert saved == EMPTY + b"Hardware 8TML.\n" + queued_source, repr(saved)
            mark("shipping-editor-queued-typing-wrap-scroll-delete-return-exact-source")
            (out / "editor-created.8tml").write_bytes(saved)
            mark("shipping-editor-create-body-save-basename-exact-source")
            put(folder + "/SEE64YOU.REC", saved)
            launch("SEE64YOU.PRG", "Recovery: Y open")
            keys(b"Y")
            wait("Recovered snapshot", "editor-recovered")
            keys(b"\x11" * 4 + native("Updated "))
            save_exit("T8EDIT2")
            resaved = fetch(docs_dir + "/T8EDIT2.8tml")
            assert resaved == EMPTY + b"Updated Hardware 8TML.\n" + queued_source, repr(resaved)
            (out / "editor-recovered-edited.8tml").write_bytes(resaved)
            mark("shipping-editor-recovery-reopen-edit-save-exact-source")
        if args.multiformat and not args.storage_only:
            # Use the shipped recovery and exit/Save As UI with ordinary
            # buffered keys. Modifier-based New/Open are separate gates.
            # Tested-firmware FTP refused readback of the zero-byte
            # snapshot; create that fixture natively and verify both ends
            # through REST :info instead of RETR.
            ensure_docs()
            cases = [
                    (RECOVERY_NAMES[1], STYLE, "M8UISTYLE", "8SS"),
                    (RECOVERY_NAMES[2], TEXT, "M8UITEXT", "TEXT"),
                    (RECOVERY_NAMES[2], TEXT, "M8UIMD.md", "TEXT"),
                    (RECOVERY_NAMES[2], b"", "M8UIZERO", "TEXT")]
            if args.replace_check:
                cases.extend((RECOVERY_NAMES[2], data, name, "TEXT")
                             for name, (data, _, _) in REPLACE_CASES.items())
            for snapshot, source, basename, kind in cases:
                if source:
                    put(folder + "/" + snapshot, source)
                else:
                    empty_fixtures.update((folder + "/" + snapshot, docs_dir + "/M8UIZERO.txt"))
                    launch(probe_name, "C CAPTURE T TEST R RESTORE")
                    keys(b"Z")
                    wait("EMPTY RECOVERY CREATED", "native-empty-recovery")
                    exitcheck("native-empty-recovery-exit")
                    info = json.loads(api("files/" + (folder + "/" + snapshot).lstrip("/") + ":info"))
                    assert not info["errors"] and info["files"]["size"] == 0
                    mark("native-DOS-zero-byte-plain-text-snapshot-created")
                launch("SEE64YOU.PRG", "Recovery: Y open")
                keys(b"Y")
                recovered = wait("Recovered snapshot", basename + "-recovered")
                assert kind in recovered.splitlines()[0], recovered
                if basename in REPLACE_CASES:
                    _, choice, count = REPLACE_CASES[basename]
                    keys(b"\x8b")  # F6
                    wait("Find:", basename + "-find")
                    keys(native("qq") + b"\r")
                    wait("With:", basename + "-with")
                    keys(native("xyz") + b"\r")
                    wait("R=one A=all:", basename + "-choice")
                    keys(choice + b"\r")
                    message = "Replaced one match" if choice == b"R" else f"Replaced {count} matches"
                    wait(message, basename + "-done", timeout=180)
                    source = source.replace(b"qq", b"xyz", count)
                save_exit(basename)
                suffix = ".8ss" if kind == "8SS" else ".txt"
                filename = basename if "." in basename else basename + suffix
                path = docs_dir + "/" + filename
                if source:
                    assert fetch(path) == source
                else:
                    info = json.loads(api("files/" + path.lstrip("/") + ":info"))
                    assert not info["errors"] and info["files"]["size"] == 0
                assert not any(p.rsplit("/", 1)[-1].upper() == snapshot for p in ftp.nlst(folder))
                mark("shipping-" + basename + "-recovery-kind-save-as-exact-source")
                if basename in REPLACE_CASES:
                    mark(f"shipping-{basename}-replace-{count}-exact-source")
        if not args.settings_only and not args.recovery_only:
            ensure_docs()
            put(docs_dir + "/T8IN.8tml", SOURCE)
            if args.large_source:
                put(docs_dir + "/T8LARGE.8tml", LARGE)
            put(docs_dir + "/T8BAD.8tml", EMPTY + b"bad\x80input")
            if args.multiformat:
                for name, data in MULTIFORMAT_INPUTS.items():
                    put(docs_dir + "/" + name, data)
            for label, source in benchmark_sources.items():
                put(docs_dir + "/T8LOAD" + label + ".8tml", source)
            launch(probe_name, "C CAPTURE T TEST R RESTORE")
            keys(b"T")
            wait("8TML STORAGE TESTS PASSED", "native-storage-tests",
                 timeout=2400 if args.large_source or args.storage_only else 300 if args.multiformat else 70)
            refresh_ftp()
            if args.multiformat:
                wait("MULTIFORMAT STORAGE TESTS PASSED", "multiformat-native-tests")
                for name, expected in {"M8NEWSS.8ss": b"", "M8NEWTXT.txt": b"",
                        "M8COPY.8ss": STYLE, "M8COPY.8ss.bak": STYLE + b"!",
                        "M8RECOVER.8ss": STYLE + b"!", "M8OUT.md": TEXT,
                        "M8RAWOUT.txt": MULTIFORMAT_INPUTS["M8RAW"]}.items():
                    assert fetch(docs_dir + "/" + name) == expected, name
                assert not any(p.rsplit("/", 1)[-1].upper() == "M8INVALID.8TML" for p in ftp.nlst(docs_dir))
                mark("native-multiformat-exact-open-save-recovery-empty-CRLF-and-8SS-rollback-collisions")
            if args.source_benchmark:
                raw = mem(0xc500, 50)
                (out / "native-source-benchmark.bin").write_bytes(raw)
                assert raw[:4] == b"S8T1", "Incomplete native benchmark record"
                frequency = int.from_bytes(raw[4:8], "little")
                assert 0 < frequency <= 1000, "Invalid native CLOCKS_PER_SEC"
                rows = []
                for index, (label, source) in enumerate(benchmark_sources.items()):
                    offset = 8 + index * 14
                    assert int.from_bytes(raw[offset:offset + 2], "little") == len(source)
                    ticks = [int.from_bytes(raw[offset + 2 + op * 4:offset + 6 + op * 4], "little")
                             for op in range(3)]
                    assert fetch(docs_dir + "/T8LOAD" + label + ".8tml") == source
                    assert fetch(docs_dir + "/T8SAVE" + label + ".8tml") == source
                    rows.append({"bytes": len(source), "open_ticks": ticks[0],
                                 "save_as_new_ticks": ticks[1], "reopen_ticks": ticks[2],
                                 "source_sha256": hashlib.sha256(source).hexdigest()})
                state["native_source_benchmark"] = {
                    "scope": "Native compiled source/storage/DOS open-save-reopen; excludes shipping UI startup; REST-assisted, not physical keyboard",
                    "CLOCKS_PER_SEC": frequency, "rows": rows}
                mark("native-DOS-source-1-16-60-KiB-exact-readback-and-clock-ticks")
            exitcheck("native-storage-probe-exit")
            expected = SOURCE.replace(b"\r\n", b"\n") + b"Hardware edit.\n!"
            assert fetch(docs_dir + "/T8COPY.8tml.tmp") == expected
            assert fetch(docs_dir + "/T8COPY.8tml") == expected[:-1]
            assert not any(path.rsplit("/", 1)[-1].upper() == "T8COPY.8TML.BAK"
                           for path in inventory(folder))
            mark("native-save-original-restored-and-temp-backup-collisions-preserve-exact-bytes")
            assert fetch(docs_dir + "/T8RECOVER.8tml") == expected
            assert fetch(docs_dir + "/T8EMPTY.8tml") == EMPTY
            assert fetch(docs_dir + "/" + "x" * 28 + ".8tml") == EMPTY
            assert fetch(docs_dir + "/T8IN.8tml") == SOURCE
            assert fetch(docs_dir + "/T8BAD.8tml") == EMPTY + b"bad\x80input"
            if args.large_source:
                assert fetch(docs_dir + "/T8MAXCOPY.8tml") == LARGE
                mark("native-real-DOS-61440-byte-open-save-reopen-exact-source")
            (out / "native-storage-recovered.8tml").write_bytes(expected)
            mark("native-real-DOS-open-edit-save-metadata-CRLF-empty-filename-limit-injected-fault-recovery")
            if args.status_check:
                launch("SEE64YOU.PRG", "FILE EDIT SEARCH FORMAT")
                keys(native("abc") + b"\x86")
                wait("Nothing selected", "status-message-before-cursor")
                keys(b"\x9d")
                wait("Ln 00005 Col 00003", "status-restored-by-cursor")
                keys(b"\x1d")
                wait("Ln 00005 Col 00004", "status-cursor-at-eof")
                keys(b"\x86")
                wait("Nothing selected", "status-message-before-typing")
                keys(native("x"))
                updated = wait("Ln 00005 Col 00005", "status-restored-by-typing")
                assert "ABCX" in updated
                # Cross a full DOS block so this checks the shipping
                # Editor's transfer workspace as well as the status row.
                tail = b"0123456789" * 54
                keys(tail)
                wait("Ln 00005 Col 00545", "status-save-crosses-block")
                save_exit("T8STATUS")
                refresh_ftp()
                assert fetch(docs_dir + "/T8STATUS.8tml") == EMPTY + b"abcx" + tail
                mark("shipping-status-restores-after-arrow-and-typing-and-saves-exact-source")
            if not args.storage_only:
                if args.publisher_acceptance:
                    from publisher_c64u_acceptance import run as publisher_acceptance
                    publisher_acceptance(folder=folder, docs_dir=docs_dir, fetch=fetch, put=put,
                                         keys=keys, native=native, wait=wait, launch=launch,
                                         exitcheck=exitcheck, mark=mark, screen=screen,
                                         state=state, save=save)
                before_picker = inventory(folder)
                launch("S64PUB.PRG", "[0] EXIT TO BASIC")
                if args.publisher_mouse:
                    def mouse_event(event):
                        req = urllib.request.Request("http://" + args.host + "/v1/machine:input",
                            data=json.dumps({"events": [event]}).encode("ascii"),
                            headers={"Content-Type": "application/json"})
                        with urllib.request.urlopen(req, timeout=12) as response:
                            assert not json.load(response)["errors"]
                        deadline = time.monotonic() + 6
                        while json.loads(api("machine:input"))["mouse"]["pending"]:
                            if time.monotonic() > deadline:
                                raise RuntimeError("Mouse events still pending")
                            time.sleep(.05)
                        time.sleep(.15)

                    def mouse_path(steps):
                        mouse_event({"kind": "mouse", "path": steps, "interval_ms": 35})

                    def tap_left():
                        mouse_event({"kind": "mouse", "inputs": ["left"], "transition": "tap"})

                    try:
                        # Align to the top-left edge, then click within the
                        # labelled buttons. Small deltas avoid POT wraparound.
                        mouse_path([[-8, -8]] * 42)
                        mouse_path([[4, 4]] * 23)
                        tap_left()
                        wait("[7] TYPE NAME", "publisher-mouse-open-picker", timeout=20)
                        mouse_path([[-4, 4]] * 16)
                        tap_left()
                        wait("[0] EXIT TO BASIC", "publisher-mouse-back", timeout=20)
                    finally:
                        mouse_event({"kind": "release_all"})
                    assert not json.loads(api("machine:input"))["mouse"]["attached"]
                    mark("shipping-publisher-REST-mouse-open-and-back")
                keys(b"1")
                page = wait("[7] TYPE NAME", "publisher-docs-picker")
                for number in range(4):
                    row = re.search(r"\[([1-6])\] (T8(?:EDIT2?|EMPTY|COPY|RECOVER)\.8TML)", page)
                    if row:
                        break
                    assert "NEXT PAGE AVAILABLE" in page, "Disposable source missing from docs picker"
                    keys(b"9")
                    page = wait("[7] TYPE NAME", f"publisher-docs-page-{number + 1}")
                assert row, "Disposable source outside bounded picker pages"
                keys(row.group(1).encode("ascii"))
                loaded_screen = wait("Local source loaded", "publisher-numbered-source", timeout=300)
                assert row.group(2) in loaded_screen
                keys(b"1")
                wait("[7] TYPE NAME", "publisher-typed-picker")
                keys(b"7")
                wait("OPEN SOURCE:", "publisher-typed-prompt")
                keys(native("T8IN") + b"\r")
                wait("Local source loaded", "publisher-typed-source", timeout=300)
                assert "T8IN.8TML" in screen("publisher-typed-source-identity")
                keys(b"1")
                wait("[7] TYPE NAME", "publisher-cancel-picker")
                keys(b"0")
                cancelled = wait("[0] EXIT TO BASIC", "publisher-cancel-keeps-source")
                assert "T8IN.8TML" in cancelled
                keys(b"0")
                exitcheck("publisher-docs-local-exit")
                assert inventory(folder) == before_picker, "Read-only Publisher changed app files"
                mark("shipping-publisher-docs-numbered-typed-cancel-source-and-files-preserved")
            if args.reference_tools:
                sources = [out / "native-storage-recovered.8tml"]
                if not args.storage_only:
                    sources += [out / "editor-created.8tml", out / "editor-recovered-edited.8tml"]
                command = ["python3", str(args.reference_tools.resolve() / "8tml"), "check", "-v",
                           *(str(path) for path in sources)]
                result = subprocess.run(command, cwd=ROOT, text=True, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT)
                (out / "validator.txt").write_text(result.stdout)
                assert result.returncode == 0, result.stdout
                mark("external-reference-validator-zero-errors")

    except BaseException as error:
        state["error"] = repr(error)
        save()
        raise
    finally:
        if state["active"]:
            try:
                if "READY." not in screen("failure-screen"):
                    keys(b"\x03")
                    time.sleep(.5)
                    exit_screen = screen("failure-exit")
                    if "S SAVE  D DISCARD" in exit_screen:
                        keys(b"D")
                    elif "EXIT TO BASIC? Y/N" in exit_screen:
                        keys(b"Y")
                    elif "REU ERR" in exit_screen and "Y=EXIT" in exit_screen:
                        keys(b"Y")
                    elif "[0] EXIT TO BASIC" in exit_screen:
                        keys(b"0")
                basic("failure-basic")
            except Exception as error:
                state["exit_error"] = repr(error)
                save()
        if not state["active"]:
            try:
                if state.get("dos_context_captured"):
                    launch(probe_name, "C CAPTURE T TEST R RESTORE")
                    for offset in range(0, len(context_before), 128):
                        api("machine:writemem", "PUT", address=f"{0xc000 + offset:04X}",
                            data=context_before[offset:offset + 128].hex())
                    assert mem(0xc000, 1024) == context_before
                    keys(b"R")
                    wait("DOS CONTEXT RESTORED", "dos-context-restored")
                    exitcheck("context-restore-exit")
                    state["dos_context_restored"] = True
                    save()
                refresh_ftp()
                known_temporary = {name.upper() for name in reserved}
                known_temporary.update((name + ".tmp").upper() for name in reserved)
                known_temporary.update((name + ".bak").upper() for name in reserved)
                known_temporary.update(RECOVERY_NAMES + tuple(n + ".TMP" for n in RECOVERY_NAMES)
                                       + ("S64JRN0.DAT", "S64JRN1.DAT"))
                current = inventory(folder) if folder_existed or state["created_folder"] else {}
                assert all(path in originals
                           or path.removeprefix(folder + "/") in FILES
                           or path.rsplit("/", 1)[-1].upper() in known_temporary
                           for path in current), "Unexpected new file; preserve it for review"
                expected_files = dict(originals)
                if args.keep_package:
                    expected_files.update({folder + "/" + name: candidate[name] for name in FILES})
                for path in current:
                    if path not in expected_files:
                        ftp.delete(path)
                for path, data in expected_files.items():
                    if current.get(path) != data:
                        put(path, data)
                assert (inventory(folder) if folder_existed or state["created_folder"] else {}) == expected_files
                if args.keep_package:
                    state["installed_package_sha256"] = {name: hashlib.sha256(candidate[name]).hexdigest() for name in FILES}
                    state["nonpackage_files_preserved"] = True
                # A failed first Editor save can create docs before ensure_docs
                # runs. Remove only a new empty directory after file restoration.
                if not docs_existed and any(
                        p.rstrip("/").rsplit("/", 1)[-1].lower() == "docs"
                        for p in ftp.nlst(folder)):
                    state["created_docs"] = True
                    ftp.cwd(folder)
                    ftp.rmd(docs_dir)
                    state["created_docs_removed"] = True
                if state["created_system"] and not args.keep_package:
                    ftp.cwd(folder)
                    ftp.rmd(system_dir)
                    state["created_system_removed"] = True
                if state["created_folder"] and not args.keep_package:
                    assert not state.get("dos_context_captured") or state.get("dos_context_restored"), \
                        "Restore captured DOS contexts before removing test folder"
                    ftp.cwd(volume)
                    ftp.rmd(folder)
                    state["created_folder_removed"] = True
                expected_roots = root_names if folder_existed or not args.keep_package else sorted(root_names + [folder])
                assert sorted(ftp.nlst(volume)) == expected_roots
                if protected_sd is not None:
                    assert sorted(ftp.nlst("/sd")) == protected_sd_roots, "Protected SD root changed"
                    current_sd = inventory("/sd/SEE64YOU") if protected_sd_folder_existed else {}
                    assert current_sd == protected_sd, "Protected SD app folder changed"
                    state["protected_sd_unchanged"] = True
                setlive(53297, prior)
                for address, value in zip((53280, 53281, 646), colours):
                    setlive(address, value)
                assert live(53297) == prior
                assert [live(a) for a in (53280, 53281, 646)] == colours
                assert mem(0x314, 2) == irq and api("drives") == drives and api("configs/*") == configs
                basic("restored-basic")
                restore_scratch()
                if benchmark_before is not None:
                    api("machine:writemem", "PUT", address="C500", data=benchmark_before.hex())
                    assert mem(0xc500, 50) == benchmark_before, "Benchmark scratch restoration differs"
                    state["benchmark_scratch_restored"] = True
                keys(b"NEW\r")
                wait("READY.", "restored-final")
                assert mem(int.from_bytes(mem(0x2b, 2), "little"), 2) == b"\0\0"
                assert mem(827, 1) == scratch, "Scratch byte restoration differs"
                state["restored"] = True
                mark("user-files-config-machine-preserved-candidate-installed" if args.keep_package
                     else "original-files-config-machine-baseline-restored")
            except Exception as error:
                state["restore_error"] = repr(error)
                save()
        else:
            state["restoration_blocked"] = "Program active; backups retained, no reset or original-file overwrite."
            save()
        ftp.quit()
    assert state["restored"]


if __name__ == "__main__":
    main()
