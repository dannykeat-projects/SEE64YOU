#!/usr/bin/env python3
"""Smoke-test actual package startup/exit without Ultimate UCI emulation.

This checks absent-UCI guidance and offline menus, not SD/network acceptance.
"""
from pathlib import Path
import argparse
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/vice"))
from test_reu_probe import wait_for_monitor


def screen(monitor):
    data = monitor.read_memory(0x0400, 0x07e7)
    return "".join(chr((value & 127) + 64) if (value & 127) < 32
                   else chr(value & 127) for value in data)


def wait_text(monitor, expected, timeout=30):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        text = screen(monitor)
        if expected.upper() in text.upper():
            return
        monitor.resume()
        time.sleep(0.05)
    raise AssertionError(f"Missing {expected!r}; screen={text!r}")


def key(monitor, value):
    monitor.write_memory(0x0277, bytes((value,)))
    monitor.write_memory(0x00c6, b"\x01")
    monitor.resume()


def run(filename, prompt, exit_key, port, rom_dir, checks=(), package_dir=None,
        prompt_timeout=30):
    package = package_dir or ROOT / "client/build/independent-package/SEE64YOU"
    out = ROOT / "client/build/independent-vice"
    out.mkdir(parents=True, exist_ok=True)
    command = ["xvfb-run", "-a", "x64sc", "+sound", "-reu", "-reusize", "16384",
               "-autostartprgmode", "1", "-binarymonitor",
               "-binarymonitoraddress", f"ip4://127.0.0.1:{port}"]
    for kind in ("kernal", "basic", "chargen"):
        rom = rom_dir / f"{kind}.rom"
        if not rom.is_file():
            raise RuntimeError(f"Missing ROM fixture: {rom}")
        command += [f"-{kind}", str(rom)]
    with (out / f"{filename}.log").open("w") as log:
        process = subprocess.Popen(command + ["-autostart", str(package / filename)],
                                   stdout=log, stderr=log)
        monitor = None
        try:
            monitor = wait_for_monitor("127.0.0.1", port, 20)
            wait_text(monitor, prompt, timeout=prompt_timeout)
            for value, status in checks:
                key(monitor, value)
                wait_text(monitor, status)
            key(monitor, exit_key)
            wait_text(monitor, "READY.")
            # Prove BASIC executes input after exit rather than merely showing READY.
            monitor.write_memory(0xc000, b"\x00")
            for value in b"POKE49152,165\r":
                key(monitor, value)
                time.sleep(0.03)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if monitor.read_memory(0xc000, 0xc000) == b"\xa5":
                    print(f"VICE packaged {filename}: startup, {len(checks)} unavailable-service checks, "
                          "exit, responsive BASIC passed")
                    break
                monitor.resume()
                time.sleep(0.05)
            else:
                raise AssertionError(f"{filename}: BASIC did not execute POKE after exit")
            key(monitor, 147)
            for value in b'PRINT"YEH"\r':
                key(monitor, value)
                time.sleep(0.03)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                text = screen(monitor)
                assert "OUT OF MEMORY" not in text, (filename, text)
                if any(text[i:i+40].startswith("YEH ") for i in range(0, 1000, 40)):
                    print(f"VICE packaged {filename}: BASIC string PRINT passed")
                    break
                monitor.resume()
                time.sleep(0.05)
            else:
                raise AssertionError(f"{filename}: BASIC string PRINT did not execute")
        finally:
            if monitor is not None:
                monitor.quit()
                monitor.close()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom-dir", type=Path, required=True,
                        help="Compatible locally provided C64 ROM directory")
    parser.add_argument("--package-dir", type=Path,
                        help="Exact SEE64YOU package directory to exercise")
    args = parser.parse_args()
    run("SEE64YOU.PRG", "R RECHECK    X EXIT", ord("X"), 6544, args.rom_dir, package_dir=args.package_dir)
    run("S64PUB.PRG", "[0] EXIT TO BASIC", ord("0"), 6545, args.rom_dir,
        ((ord("3"), "Choose local source first"),
         (ord("2"), "[2] BROWSE SERVER"),
         (ord("1"), "REMOTE NAME:"),
         (3, "[3] REVIEW & PUBLISH"),
         (ord("1"), "C64U DOS unavailable"),
         (ord("4"), "C64U network target unavailable")), package_dir=args.package_dir)
    run("S64CFG.PRG", "SEE64YOU PUBLISHING SETTINGS", ord("0"), 6546, args.rom_dir,
        ((ord("5"), "SAVE FAILED - DOS UNAVAILABLE"),), package_dir=args.package_dir)
