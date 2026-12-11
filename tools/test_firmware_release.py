"""Offline regression checks: reject damaged/stale images before opening a port."""
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import auto_verify
import firmware_release as release


class ReleaseChecks(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="cupmat-release-test-")
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.snapshot = {"main/main.c": "example-source-hash"}
        assets = []
        for offset, name in release.IMAGES.items():
            p = self.directory / name
            p.write_bytes(b"image:" + name.encode())
            assets.append({"offset": offset, "file": name, "size_bytes": p.stat().st_size,
                           "sha256": release.sha256(p)})
        (self.directory / "sdkconfig.build").write_text("CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y\n")
        self.manifest = {"schema": 1, "project_name": "cup_mat_fw", "target": "esp32", "compiler": "gcc",
                         "hardware_validated": False, "flash_settings": {"flash_mode": "dio", "flash_freq": "40m", "flash_size": "8MB"},
                         "assets": assets, "sdkconfig_sha256": release.sha256(self.directory / "sdkconfig.build"),
                         "source_sha256": self.snapshot, "source_snapshot_sha256": release.snapshot_hash(self.snapshot)}
        self.save_manifest()

    def save_manifest(self):
        (self.directory / "manifest.json").write_text(json.dumps(self.manifest), encoding="utf-8")

    def test_intact_package_is_accepted(self):
        self.assertEqual(release.verify_release(self.directory)["target"], "esp32")

    def test_corrupt_image_is_rejected(self):
        (self.directory / "cup_mat_fw.bin").write_bytes(b"corrupted")
        with self.assertRaisesRegex(ValueError, "固件文件校验失败"):
            release.verify_release(self.directory)

    def test_stale_source_is_rejected(self):
        with patch.object(release, "source_snapshot", return_value={"main/main.c": "new-source"}):
            with self.assertRaisesRegex(ValueError, "当前主工程不同"):
                release.verify_release(self.directory, require_current=True)

    def test_changed_configuration_is_rejected(self):
        (self.directory / "sdkconfig.build").write_text("changed")
        with self.assertRaisesRegex(ValueError, "构建配置校验失败"):
            release.verify_release(self.directory)

    def test_overlapping_offsets_are_rejected(self):
        self.manifest["assets"][0]["offset"] = "0x8000"
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "地址或文件清单"):
            release.verify_release(self.directory)

    def test_flash_uses_package_flash_size(self):
        with patch.object(release, "source_snapshot", return_value=self.snapshot), \
             patch.object(auto_verify.subprocess, "run") as run, contextlib.redirect_stdout(io.StringIO()):
            run.return_value.returncode = 0
            self.assertTrue(auto_verify.do_flash("COM_TEST", self.directory))
            command = run.call_args.args[0]
        self.assertEqual(command[command.index("--flash_size") + 1], "8MB")
        self.assertIn(str(self.directory / "cup_mat_fw.bin"), command)

    def test_offline_check_never_opens_a_port(self):
        with patch.object(release, "source_snapshot", return_value=self.snapshot), \
             patch.object(auto_verify, "find_port", side_effect=AssertionError("must not touch serial")), \
             patch("sys.argv", ["auto_verify.py", "--check-package", "--release-dir", str(self.directory)]), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(auto_verify.main(), 0)


if __name__ == "__main__":
    unittest.main()
