import os
import tempfile
import unittest

import build_version


class TestBuildVersion(unittest.TestCase):
    def test_no_commit_returns_empty_suffix(self):
        self.assertEqual(build_version.firmware_suffix(None, False, 123456), "")
        self.assertEqual(build_version.firmware_suffix("", True, 123456), "")

    def test_clean_commit_suffix(self):
        self.assertEqual(build_version.firmware_suffix("abc1234", False, 999999), "+gabc1234")

    def test_dirty_commit_suffix_uses_timestamp_modulo(self):
        self.assertEqual(
            build_version.firmware_suffix("abc1234", True, 1766160123),
            "+gabc1234.dirty.160123",
        )
        self.assertNotEqual(
            build_version.firmware_suffix("abc1234", True, 1766160123),
            build_version.firmware_suffix("abc1234", True, 1766160124),
        )

    def test_header_text_format(self):
        text = build_version.header_text("+gabc1234", "2026-12-19")
        self.assertIn('#pragma once', text)
        self.assertIn('#define CAPI_FIRMWARE_SUFFIX "+gabc1234"', text)
        self.assertIn('#define CAPI_FIRMWARE_DATE "2026-12-19"', text)

    def test_write_if_changed_skips_identical_content(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "capi_build_version.h")
            text = build_version.header_text("+g1234567", "2026-12-19")
            build_version.write_if_changed(path, text)
            st1 = os.stat(path)
            os.utime(path, (st1.st_atime - 10, st1.st_mtime - 10))
            old_mtime = os.stat(path).st_mtime
            build_version.write_if_changed(path, text)
            self.assertEqual(os.stat(path).st_mtime, old_mtime)
            build_version.write_if_changed(path, text + "// changed\n")
            self.assertNotEqual(os.stat(path).st_mtime, old_mtime)


if __name__ == "__main__":
    unittest.main()
