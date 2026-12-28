"""Exercise acceptance-harness retry, directory ownership, empty-fixture
readback and scratch restoration without hardware."""
import ast
import ftplib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock
import urllib.error
import urllib.parse
import urllib.request

ROOT = Path(__file__).resolve().parents[2]


def extract(name, scope):
    tree = ast.parse((ROOT / "tools/test_8tml_c64u.py").read_text())
    main = next(node for node in tree.body
                if isinstance(node, ast.FunctionDef) and node.name == "main")
    function = next(node for node in main.body
                    if isinstance(node, ast.FunctionDef) and node.name == name)
    exec(compile(ast.Module(body=[function], type_ignores=[]),
                 "<acceptance-harness>", "exec"), scope)
    return scope[name]


class ReplaceCheckCliTest(unittest.TestCase):
    """--replace-check needs --multiformat and neither mode flag."""

    def run_replace_check(self, *extra):
        with tempfile.TemporaryDirectory() as output:
            result = subprocess.run(
                [sys.executable, "-B", str(ROOT / "tools/test_8tml_c64u.py"),
                 "--host", "unused", "--output", output, "--replace-check", *extra],
                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn("--replace-check requires", result.stderr)

    def test_replace_check_without_multiformat(self):
        self.run_replace_check()

    def test_replace_check_with_settings_only(self):
        self.run_replace_check("--multiformat", "--settings-only")

    def test_replace_check_with_storage_only(self):
        self.run_replace_check("--multiformat", "--storage-only")


class Reply:
    def __enter__(self): return self
    def __exit__(self, *unused): return False
    def read(self): return b"response"


class ApiTests(unittest.TestCase):
    def make_api(self, outcomes):
        opener = Mock(side_effect=outcomes)
        sleep, save = Mock(), Mock()
        state = {}
        scope = dict(
            args=SimpleNamespace(host="192.0.2.1"), state=state,
            save=save, time=SimpleNamespace(sleep=sleep),
            urllib=SimpleNamespace(
                error=urllib.error, parse=urllib.parse,
                request=SimpleNamespace(Request=urllib.request.Request,
                                        urlopen=opener)))
        return extract("api", scope), opener, sleep, save, state

    def test_get_transient_failures_recover(self):
        api, opener, sleep, save, state = self.make_api([
            TimeoutError("busy"), urllib.error.URLError("temporary"), Reply()])
        self.assertEqual(api("machine:readmem", address="0400", length=1000),
                         b"response")
        self.assertEqual(opener.call_count, 3)
        self.assertEqual(sleep.call_count, 2)
        self.assertEqual(save.call_count, 2)
        self.assertEqual(len(state["api_read_retries"]), 2)
        for call in opener.call_args_list:
            request = call.args[0]
            self.assertEqual(request.get_method(), "GET")
            self.assertEqual(request.full_url,
                             "http://192.0.2.1/v1/machine:readmem?address=0400&length=1000")
            self.assertEqual(call.kwargs, {"timeout": 12})
        for call in sleep.call_args_list:
            self.assertEqual(call.args, (.5,))

    def test_get_exhaustion_is_bounded_to_three_attempts(self):
        for error in (TimeoutError("busy"), urllib.error.URLError("offline")):
            with self.subTest(error=type(error).__name__):
                api, opener, sleep, save, state = self.make_api([error] * 3)
                with self.assertRaises(type(error)) as raised:
                    api("info")
                self.assertIs(raised.exception, error)
                self.assertEqual(opener.call_count, 3)
                self.assertEqual(sleep.call_count, 2)
                self.assertEqual(save.call_count, 2)
                self.assertEqual(len(state["api_read_retries"]), 2)

    def test_put_is_never_replayed(self):
        for error in (TimeoutError("uncertain write"),
                      urllib.error.URLError("uncertain write")):
            with self.subTest(error=type(error).__name__):
                api, opener, sleep, save, state = self.make_api([error, Reply()])
                with self.assertRaises(type(error)) as raised:
                    api("machine:writemem", "PUT", address="0277", data="59")
                self.assertIs(raised.exception, error)
                self.assertEqual(opener.call_count, 1)
                self.assertEqual(opener.call_args.args[0].get_method(), "PUT")
                sleep.assert_not_called()
                save.assert_not_called()
                self.assertNotIn("api_read_retries", state)

    def test_http_error_is_not_retried(self):
        error = urllib.error.HTTPError("http://192.0.2.1/v1/info", 503,
                                       "Unavailable", {}, None)
        api, opener, sleep, save, state = self.make_api([error, Reply()])
        with self.assertRaises(urllib.error.HTTPError) as raised:
            api("info")
        self.assertIs(raised.exception, error)
        self.assertEqual(opener.call_count, 1)
        sleep.assert_not_called()
        save.assert_not_called()
        self.assertNotIn("api_read_retries", state)


class ExitColourTests(unittest.TestCase):
    def make_check(self, observed, empty_program_link=None):
        state, save, mark = {}, Mock(), Mock()
        values = dict(zip((53280, 53281, 646), observed))
        values[53297] = 0
        ticks = iter((b"\0\0\0", b"\0\0\1"))
        def memory(address, length):
            if address == 0x2b:
                return (b"\x01\x08\x03\x08" if empty_program_link is not None
                        else b"\x01\x08\x20\x08")
            if address == 0x0801:
                return empty_program_link
            return b"irq" if address == 0x314 else next(ticks)
        check = extract("exitcheck", dict(
            basic=Mock(), live=values.__getitem__, state=state, save=save,
            colours=[254, 246, 14], prior=0, mem=memory, irq=b"irq",
            api=Mock(return_value=b"drives"), drives=b"drives",
            time=SimpleNamespace(sleep=Mock()), mark=mark))
        return check, state, save, mark

    def test_original_colours_pass_ignoring_unused_vic_bits(self):
        check, state, save, mark = self.make_check([14, 6, 14])
        check("clean-confirmed-exit")
        self.assertEqual(state["editor_exit_colours"], [14, 6, 14])
        save.assert_called_once_with()
        mark.assert_called_once()

    def test_editor_palette_fails_before_cleanup_can_hide_it(self):
        check, state, save, mark = self.make_check([0, 0, 1])
        with self.assertRaisesRegex(AssertionError, "did not restore colours"):
            check("clean-confirmed-exit")
        self.assertEqual(state["editor_exit_colours"], [0, 0, 1])
        save.assert_called_once_with()
        mark.assert_not_called()

    def test_empty_basic_workspace_rejects_a_stale_program_link(self):
        check, _, _, mark = self.make_check([14, 6, 14], b"\x0b\x08")
        with self.assertRaisesRegex(AssertionError, "application line link"):
            check("clean-confirmed-exit")
        mark.assert_not_called()


class DocsOwnershipTests(unittest.TestCase):
    def make_ensure(self, existed, names):
        folder = "/sd/SEE64YOU"
        entries = list(names)
        def mkdir(path):
            self.assertEqual(path, folder + "/docs")
            entries.append(path)
        ftp = SimpleNamespace(nlst=Mock(return_value=entries),
                              mkd=Mock(side_effect=mkdir))
        state, save = {"created_docs": False}, Mock()
        ensure = extract("ensure_docs", dict(
            folder=folder, docs_dir=folder + "/docs", ftp=ftp,
            docs_existed=existed, state=state, save=save))
        return ensure, ftp, state, save

    def test_absent_docs_created_once_and_owned_by_test(self):
        ensure, ftp, state, save = self.make_ensure(False, [])
        ensure()
        ensure()
        ftp.mkd.assert_called_once_with("/sd/SEE64YOU/docs")
        self.assertTrue(state["created_docs"])
        self.assertTrue(save.called)

    def test_existing_docs_preserves_user_ownership(self):
        ensure, ftp, state, save = self.make_ensure(
            True, ["/sd/SEE64YOU/DOCS/"])
        ensure()
        ftp.mkd.assert_not_called()
        self.assertFalse(state["created_docs"])
        save.assert_not_called()

    def test_editor_created_docs_remains_test_owned(self):
        ensure, ftp, state, save = self.make_ensure(
            False, ["/sd/SEE64YOU/docs"])
        ensure()
        ftp.mkd.assert_not_called()
        self.assertTrue(state["created_docs"])
        save.assert_called_once_with()


class EmptySnapshotFetchTests(unittest.TestCase):
    """Tested-firmware FTP refuses RETR of a zero-byte file. fetch() must
    tolerate 550 only for the exact empty snapshot paths, and only after
    REST :info confirms size zero; every other error propagates."""

    SNAPSHOT = "/sd/SEE64YOU/SEE64YOU.TXT.REC"
    SAVED = "/sd/SEE64YOU/docs/M8UIZERO.txt"

    def make_fetch(self, retr, info=None, staged=True):
        api = Mock(return_value=json.dumps(
            info if info is not None else {"errors": [], "files": {"size": 0}}
        ).encode("ascii"))
        fetch = extract("fetch", dict(
            io=io, ftplib=ftplib, json=json,
            empty_fixtures={self.SNAPSHOT, self.SAVED} if staged else set(),
            api=api, ftp=SimpleNamespace(retrbinary=retr)))
        return fetch, api

    def test_original_inventory_and_partial_reads_fail_closed(self):
        for staged in (False, True):
            def retr(command, sink):
                if staged:
                    sink(b"partial")
                raise ftplib.error_perm("550 refused")
            fetch, api = self.make_fetch(retr, staged=staged)
            with self.assertRaises(ftplib.error_perm):
                fetch(self.SNAPSHOT)
            api.assert_not_called()

    def test_successful_retr_is_unchanged(self):
        def retr(command, sink):
            self.assertEqual(command, "RETR " + self.SAVED)
            sink(b"exact bytes")
        fetch, api = self.make_fetch(retr)
        self.assertEqual(fetch(self.SAVED), b"exact bytes")
        api.assert_not_called()

    def test_perm_550_on_exact_empty_fixture_with_confirmed_zero_size(self):
        def retr(command, sink):
            raise ftplib.error_perm("550 No such file")
        fetch, api = self.make_fetch(retr)
        for path in (self.SNAPSHOT, self.SAVED):
            with self.subTest(path=path):
                self.assertEqual(fetch(path), b"")
        self.assertEqual(api.call_count, 2)
        api.assert_any_call("files/sd/SEE64YOU/SEE64YOU.TXT.REC:info")
        api.assert_any_call("files/sd/SEE64YOU/docs/M8UIZERO.txt:info")

    def test_perm_550_propagates_for_other_paths(self):
        def retr(command, sink):
            raise ftplib.error_perm("550 No such file")
        fetch, api = self.make_fetch(retr)
        with self.assertRaises(ftplib.error_perm):
            fetch("/sd/SEE64YOU/SEE64YOU.REC")
        api.assert_not_called()

    def test_perm_550_propagates_when_info_disagrees(self):
        def retr(command, sink):
            raise ftplib.error_perm("550 No such file")
        for info in ({"errors": [], "files": {"size": 17}},
                     {"errors": ["missing"], "files": {"size": 0}}):
            with self.subTest(info=info):
                fetch, _ = self.make_fetch(retr, info)
                with self.assertRaises(ftplib.error_perm):
                    fetch(self.SNAPSHOT)

    def test_non_550_perm_propagates(self):
        def retr(command, sink):
            raise ftplib.error_perm("552 Requested file action aborted")
        fetch, api = self.make_fetch(retr)
        with self.assertRaises(ftplib.error_perm):
            fetch(self.SNAPSHOT)
        api.assert_not_called()


class ScratchRestorationTests(unittest.TestCase):
    """live() BASIC PEEKs pass through $033B. Restoring the captured byte
    must verify the readback, so a preflight refusal before staging cannot
    leave the last PEEK value in place."""

    def make_restore(self, readback):
        api, mem = Mock(), Mock(return_value=readback)
        restore = extract("restore_scratch", dict(api=api, mem=mem, scratch=b"\x00"))
        return restore, api, mem

    def test_captured_byte_is_written_and_verified(self):
        restore, api, mem = self.make_restore(b"\x00")
        restore()
        api.assert_called_once_with("machine:writemem", "PUT",
                                    address="033B", data="00")
        mem.assert_called_once_with(827, 1)

    def test_mismatched_readback_fails_loudly(self):
        restore, _, _ = self.make_restore(b"\x0e")
        with self.assertRaisesRegex(AssertionError, "Scratch byte restoration differs"):
            restore()


if __name__ == "__main__":
    unittest.main()
