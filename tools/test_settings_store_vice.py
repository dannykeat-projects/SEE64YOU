#!/usr/bin/env python3
"""Exercise independent Settings storage with simulated DOS in VICE."""
from __future__ import annotations

import argparse
import subprocess
import sys
import time
from pathlib import Path

sys.dont_write_bytecode = True
import build_editor_overlay_fit as fit

ROOT = Path(__file__).resolve().parents[1]
CLIENT = ROOT / "client"
OUT = CLIENT / "build" / "settings-store-vice"

MAIN = r"""
#include <stdint.h>
#include <string.h>

#include "platform/dos.h"
#include "platform/reu.h"
#include "publisher/settings_store.h"

static uint8_t stored[512];
static uint8_t temporary[512];
static uint16_t stored_length;
static uint16_t temporary_length;
static const uint8_t* read_source;
static uint16_t read_length;
static uint16_t read_offset;
static uint8_t read_open;
static uint8_t write_open;
static S64Dos dos;
static S64SettingsExchange settings;
static S64SettingsExchange loaded;
static uint8_t corrupt_temporary;

static void require(uint8_t passed, uint8_t step)
{
    *(volatile uint8_t*)0xc060 = step;
    if (!passed) {
        *(volatile uint8_t*)0xc062 = step;
        *(volatile uint8_t*)0xc061 = 0x5au;
        for (;;) {}
    }
}

static S64UciResult mock_execute(
    const S64UciCommandPart* parts,
    uint8_t part_count,
    S64UciReply* reply)
{
    if (!parts || part_count != 2u
        || parts[0].length != 3u
        || parts[0].data[0] != S64_DOS_TARGET_PRIMARY
        || parts[0].data[1] != 0x02u
        || parts[0].data[2] != 0x06u) {
        return S64_UCI_PROTOCOL_ERROR;
    }
    temporary_length = 0u;
    write_open = 1u;
    if (reply && reply->status && reply->status_capacity >= 3u) {
        reply->status[0] = '0';
        reply->status[1] = '0';
        reply->status[2] = 0;
        reply->status_length = 2u;
    }
    return S64_UCI_OK;
}

S64DosResult s64_dos_change_dir(S64Dos* dos, const char* directory)
{
    (void)dos;
    return directory ? S64_DOS_OK : S64_DOS_INVALID_ARGUMENT;
}

static const char temp_name[] = "SEE64YOU.CFG.TMP";

S64DosResult s64_dos_file_exists(
    S64Dos* dos, const char* filename, uint8_t* exists)
{
    (void)dos;
    if (!filename || !exists) return S64_DOS_INVALID_ARGUMENT;
    *exists = (!strcmp(filename, S64_SETTINGS_FILENAME) && stored_length)
        || (!strcmp(filename, temp_name) && temporary_length);
    return S64_DOS_OK;
}

S64DosResult s64_dos_open_read(S64Dos* dos, const char* filename)
{
    uint8_t exists;
    if (s64_dos_file_exists(dos, filename, &exists) != S64_DOS_OK || !exists)
        return S64_DOS_NOT_FOUND;
    /* Save verifies the temporary record before installing it. */
    read_source = !strcmp(filename, temp_name) ? temporary : stored;
    read_length = read_source == temporary ? temporary_length : stored_length;
    if (corrupt_temporary && read_source == temporary) temporary[0] ^= 1u;
    read_offset = 0u;
    read_open = 1u;
    return S64_DOS_OK;
}

S64DosResult s64_dos_read(
    S64Dos* dos, uint16_t requested, S64UciDataSink sink,
    void* context, uint16_t* bytes_read)
{
    uint16_t remaining;
    uint16_t count;
    (void)dos;
    if (bytes_read) *bytes_read = 0u;
    if (!read_open || !sink) return S64_DOS_NO_FILE_OPEN;
    remaining = (uint16_t)(read_length - read_offset);
    count = remaining < requested ? remaining : requested;
    if (count && !sink(read_source + read_offset, count, context))
        return S64_DOS_CONSUMER_ABORTED;
    read_offset = (uint16_t)(read_offset + count);
    if (bytes_read) *bytes_read = count;
    return S64_DOS_OK;
}

S64DosResult s64_dos_write(
    S64Dos* dos, const uint8_t* data, uint16_t length)
{
    (void)dos;
    if (!write_open || !data
        || (uint32_t)temporary_length + length > sizeof(temporary))
        return S64_DOS_TARGET_ERROR;
    memcpy(temporary + temporary_length, data, length);
    temporary_length = (uint16_t)(temporary_length + length);
    return S64_DOS_OK;
}

S64DosResult s64_dos_close(S64Dos* dos)
{
    (void)dos;
    read_open = 0u;
    write_open = 0u;
    return S64_DOS_OK;
}

S64DosResult s64_dos_delete_file(S64Dos* dos, const char* filename)
{
    (void)dos;
    if (!filename) return S64_DOS_INVALID_ARGUMENT;
    if (!strcmp(filename, S64_SETTINGS_FILENAME)) stored_length = 0u;
    if (!strcmp(filename, temp_name)) temporary_length = 0u;
    return S64_DOS_OK;
}

S64DosResult s64_dos_rename_file(
    S64Dos* dos, const char* filename, const char* new_name)
{
    (void)dos;
    if (!filename || !new_name
        || strcmp(filename, temp_name) != 0
        || strcmp(new_name, S64_SETTINGS_FILENAME) != 0
        || !temporary_length) {
        return S64_DOS_INVALID_ARGUMENT;
    }
    memcpy(stored, temporary, temporary_length);
    stored_length = temporary_length;
    temporary_length = 0u;
    return S64_DOS_OK;
}

int main(void)
{
    static const char key[] =
        "0123456789abcdef0123456789abcdef"
        "0123456789abcdef0123456789abcdef";
    *(volatile uint8_t*)0xc061 = 0u;
    require(s64_reu_probe() && s64_reu_probe_banks() == 256u, 1u);

    memset(&dos, 0, sizeof(dos));
    dos.execute = mock_execute;
    dos.target = S64_DOS_TARGET_PRIMARY;

    s64_settings_exchange_init(&settings);
    settings.destination_type = S64_DESTINATION_STANDARD;
    settings.allow_insecure_http = 1u;
    strcpy(settings.relay_key, "editor-1");
    strcpy(settings.direct_key, key);
    strcpy(settings.base_url, "http://example.test/publish/");

    require(s64_settings_store_save(&dos, &settings) == S64_SETTINGS_STORE_OK, 2u);
    require(stored_length == sizeof(settings) && !temporary_length, 3u);
    require(s64_settings_store_load(&dos, &loaded) == S64_SETTINGS_STORE_OK, 4u);
    require(!memcmp(&loaded, &settings, sizeof(settings)), 5u);

    strcpy(settings.base_url, "http://changed.test/publish/");
    corrupt_temporary = 1u;
    require(s64_settings_store_save(&dos, &settings) != S64_SETTINGS_STORE_OK, 6u);
    require(!temporary_length && !memcmp(stored, &loaded, sizeof(loaded)), 7u);
    corrupt_temporary = 0u;
    require(s64_settings_store_save(&dos, &settings) == S64_SETTINGS_STORE_OK, 8u);
    require(s64_settings_publish_store_load(&dos, &loaded) == S64_SETTINGS_STORE_OK, 9u);
    require(!memcmp(&loaded, &settings, sizeof(settings)), 10u);

    *(volatile uint8_t*)0xc060 = 0x80u;
    *(volatile uint8_t*)0xc061 = 0xa5u;
    *(volatile uint8_t*)0xc062 = 0u;
    for (;;) {}
}
"""

def build() -> Path:
    OUT.mkdir(parents=True, exist_ok=True)
    main = OUT / "main.c"
    main.write_text(MAIN)
    sources = [main, "src/charset.c", "src/platform/reu.c", "src/platform/reu_dma.s",
               "src/publisher/settings_store.c", "src/publisher/settings_exchange.c",
               "src/publisher/settings_validate.c"]
    flags = ["-t", "c64", "-Os", "-I", "src", "-DS64_NATIVE_PETSCII=1",
             "-DS64_REU_BUFFER=1", "-DS64_INDEPENDENT_SETTINGS=1"]
    objects = []
    for source in sources:
        obj = OUT / (Path(source).stem + ".o")
        fit.run(["cl65", *flags, "-c", "-o", str(obj), str(source)], cwd=CLIENT)
        objects.append(str(obj))
    prg = OUT / "settings-store.prg"
    fit.run(["cl65", *flags, "-o", str(prg), *objects], cwd=CLIENT)
    return prg


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--port", type=int, default=6537)
    parser.add_argument("--vice-bin", default="x64sc")
    parser.add_argument("--rom-dir", type=Path, default=Path("/tmp/see64you-roms"))
    args = parser.parse_args()

    prg = build()
    if args.build_only:
        print(prg)
        return 0

    sys.path.insert(0, str(ROOT / "tools" / "vice"))
    from test_reu_probe import wait_for_monitor

    command = [
        "xvfb-run", "-a", args.vice_bin, "+sound", "-warp",
        "-reu", "-reusize", "16384",
        "-autostartprgmode", "1",
        "-binarymonitor",
        "-binarymonitoraddress", f"ip4://127.0.0.1:{args.port}",
    ]
    for kind in ("kernal", "basic", "chargen"):
        rom = args.rom_dir / f"{kind}.rom"
        if not rom.is_file():
            raise fit.FitError(f"Missing pinned Open ROM: {rom}")
        command += [f"-{kind}", str(rom)]
    command += ["-autostart", str(prg)]

    with (OUT / "vice.log").open("w") as log:
        process = subprocess.Popen(command, stdout=log, stderr=log)
        monitor = None
        try:
            monitor = wait_for_monitor("127.0.0.1", args.port, 90)
            deadline = time.monotonic() + 90
            state = b""
            while time.monotonic() < deadline:
                state = monitor.read_memory(0xc060, 0xc062)
                if state[1] == 0xa5:
                    print("VICE Settings passed: save, corrupt temporary refusal, replacement and exact reload")
                    return 0
                if state[1] == 0x5a:
                    raise fit.FitError(
                        f"Settings storage VICE probe failed at step {state[2]}")
                monitor.resume()
                time.sleep(0.03)
            raise fit.FitError(
                f"Settings storage VICE probe timed out: {state.hex()}")
        finally:
            if monitor:
                monitor.quit()
                monitor.close()
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=10)

if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except fit.FitError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
