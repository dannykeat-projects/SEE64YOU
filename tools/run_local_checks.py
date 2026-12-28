#!/usr/bin/env python3
"""Run offline Editor checks in one isolated local batch. No C64U access."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

ROOT = Path(__file__).resolve().parents[1]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom-dir", type=Path, required=True)
    parser.add_argument("--operation", action="append", default=[],
                        help="Optional VICE latency operation, repeatable")
    args = parser.parse_args()
    roms = args.rom_dir.resolve()
    for name in ("basic.rom", "kernal.rom", "chargen.rom"):
        if not (roms / name).is_file():
            parser.error("Missing local ROM: " + name)
    for op in args.operation:
        if not re.fullmatch("[a-z0-9_]+", op):
            parser.error("Invalid operation name")
    os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
    out = ROOT / "client/build/local-checks" / time.strftime("%Y%m%d-%H%M%S")
    out.mkdir(parents=True)
    report = {"gates": {}, "packages": {}, "latency": {}}
    print(out, flush=True)

    def save():
        (out / "summary.json").write_text(json.dumps(report, indent=2) + "\n")

    def git(*argv):
        return subprocess.check_output(["git", *argv], cwd=ROOT)

    def run(name, *command):
        path = out / (name + ".log")
        report["gates"][name] = "running"
        save()
        with path.open("wb") as log:
            result = subprocess.run(command, cwd=work, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            report["gates"][name] = "failed"
            save()
            print(path.read_text(errors="replace")[-1000:], file=sys.stderr)
            raise SystemExit(f"Failed {name}, see {path}")
        report["gates"][name] = "passed"
        save()
        return path

    with TemporaryDirectory(prefix="see64you-check-") as tmp:
        work = Path(tmp) / "source"
        base = git("rev-parse", "HEAD").decode().strip()
        report["base_commit"] = base
        # Include tracked edits and new source/test files, never build receipts.
        patch = out / "tracked.patch"
        patch.write_bytes(git("diff", "--binary", base, "--", "client", "tools", "docs", "todo.md"))
        report["patch_sha256"] = digest(patch)
        subprocess.run(["git", "clone", "-q", "--shared", "--no-checkout", ROOT, work], check=True)
        run("checkout", "git", "checkout", "--detach", base)
        if patch.stat().st_size:
            run("patch", "git", "apply", "--whitespace=error", patch)
        extra = {}
        for raw in git("ls-files", "-z", "--others", "--exclude-standard", "--",
                       "client/src", "client/tests", "client/diagnostics", "tools").split(b"\0"):
            if not raw:
                continue
            name = os.fsdecode(raw)
            src = ROOT / name
            if src.is_symlink() or src.suffix not in {".c", ".h", ".s", ".py", ".sh"}:
                continue
            dest = work / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dest)
            extra[name] = digest(dest)
        report["extra_sources"] = extra
        run("diff", "git", "diff", "--check")
        report["compiler"] = subprocess.check_output(["cl65", "--version"], stderr=subprocess.STDOUT, text=True).strip()
        report["vice"] = subprocess.check_output(["x64sc", "-version"], stderr=subprocess.STDOUT, text=True).strip()
        run("harness", sys.executable, "tools/tests/c64u_acceptance_harness_test.py")
        run("host", "sh", "tools/validate.sh", "--host-only")
        run("io", sys.executable, "tools/test_editor_performance.py", "--output", out / "io.json")
        for label, root in (("sd", "/sd/"), ("usb", "/USB1/")):
            log = run(label, "make", "-B", "-C", "client", "STORAGE_ROOT=" + root, "independent-package")
            package = out / label
            shutil.copytree(work / "client/build/independent-package/SEE64YOU", package)
            hashes = {p.relative_to(package).as_posix(): digest(p) for p in sorted(package.rglob("*")) if p.is_file()}
            if len(hashes) != 10:
                raise SystemExit(f"Unexpected {label} file count")
            (out / (label + ".sha256")).write_text("".join(f"{h}  ./{n}\n" for n,h in hashes.items()))
            fit = [s for s in log.read_text(errors="replace").splitlines()
                   if re.match(r"^(\w+ overlay:|Independent Editor resident headroom:|independent-.*: BSS ends)", s)]
            report["packages"][label] = {"storage_root": root, "sha256": hashes, "fit": fit}
            run(label + "-vice", sys.executable, "tools/test_independent_programs_vice.py",
                "--rom-dir", roms, "--package-dir", package)
        for op in dict.fromkeys(args.operation):
            path = out / (op + ".json")
            run("latency-" + op, sys.executable, "tools/test_editor_latency_vice.py",
                "--rom-dir", roms, "--operation", op, "--output", path)
            report["latency"][op] = [r["ticks"] for r in json.loads(path.read_text())["rows"]]
        report["complete"] = True
        save()
        print("Offline checks passed", len(report["gates"]), "gates", report["latency"])


if __name__ == "__main__":
    main()
