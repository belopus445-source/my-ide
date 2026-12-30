#!/usr/bin/env python3
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

HERE = Path(__file__).resolve().parents[1]
SCRIPT = HERE / "package_offline.py"


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


class OfflinePackagerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.official = self.root / "official.zip"
        with zipfile.ZipFile(self.official, "w") as archive:
            archive.writestr("wrapper/Arduino IDE.exe", b"official executable fixture")
            archive.writestr("wrapper/resources/arduino-cli.exe", b"cli fixture")
            archive.writestr("wrapper/resources/icon.png", b"icon fixture")
        self.launcher = self.root / "Start-ArduinoIDE.exe"
        self.launcher.write_bytes(b"launcher fixture")
        self.readme = HERE / "ArduinoIDE-Portable-OFFLINE-README.txt"
        self.license = HERE.parent / "licenses/arduino-ide-LICENSE.txt"
        self.output = self.root / "offline.zip"

    def tearDown(self) -> None:
        self.temp.cleanup()

    def run_packager(self, archive: Path | None = None, expected_hash: str | None = None):
        archive = archive or self.official
        expected_hash = expected_hash or digest(archive)
        return subprocess.run(
            [
                sys.executable, str(SCRIPT),
                "--archive", str(archive),
                "--launcher", str(self.launcher),
                "--readme", str(self.readme),
                "--license", str(self.license),
                "--output", str(self.output),
                "--expected-sha256", expected_hash,
                "--expected-size", str(archive.stat().st_size),
            ],
            capture_output=True,
            text=True,
        )

    def test_builds_self_contained_archive(self) -> None:
        result = self.run_packager()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        with zipfile.ZipFile(self.output) as archive:
            names = set(archive.namelist())
            self.assertIn("Arduino IDE Portable/Arduino IDE.exe", names)
            self.assertIn("Arduino IDE Portable/Start-ArduinoIDE.exe", names)
            self.assertIn("Arduino IDE Portable/data/home/.arduinoIDE/", names)
            self.assertIn("Arduino IDE Portable/ArduinoIDE-LICENSE.txt", names)
            self.assertFalse(any(name.endswith("Download-ArduinoIDE.ps1") for name in names))
            self.assertIsNone(archive.testzip())

    def test_rejects_wrong_hash(self) -> None:
        result = self.run_packager(expected_hash="0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.output.exists())

    def test_rejects_path_traversal(self) -> None:
        unsafe = self.root / "unsafe.zip"
        with zipfile.ZipFile(unsafe, "w") as archive:
            archive.writestr("../escape.txt", b"must not escape")
        result = self.run_packager(archive=unsafe)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root / "escape.txt").exists())


if __name__ == "__main__":
    unittest.main()
