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
            archive.writestr(
                "wrapper/arduino-ide-electron-main.js",
                b"'use strict';\nconst os = require('os');\n",
            )
            archive.writestr(
                "wrapper/src-gen/backend/main.js",
                b"'use strict';\n// official backend bundle fixture\n",
            )
            archive.writestr(
                "wrapper/src-gen/backend/electron-main.js",
                b"'use strict';\n// official generated Electron bundle fixture\n",
            )
            archive.writestr(
                "wrapper/lib/backend/main.js",
                b"'use strict';\n// official webpack backend bundle fixture\n",
            )
            archive.writestr(
                "wrapper/lib/backend/electron-main.js",
                b"'use strict';\n// official webpack Electron bundle fixture\n",
            )
        self.runtime_data = self.root / "runtime" / "Arduino15"
        self.runtime_data.mkdir(parents=True)
        (self.runtime_data / "package_index.json").write_text(
            '{"packages":[{"name":"builtin","tools":['
            + ",".join(
                '{"name":"' + tool + '"}' for tool in (
                    "serial-discovery", "mdns-discovery", "serial-monitor"
                )
            )
            + ']}]}',
            encoding="utf-8",
        )
        (self.runtime_data / "library_index.json").write_text(
            '{"libraries":[]}', encoding="utf-8"
        )
        for tool in ("serial-discovery", "mdns-discovery", "serial-monitor"):
            tool_directory = (
                self.runtime_data / "packages" / "builtin" / "tools" / tool / "1.0.0"
            )
            tool_directory.mkdir(parents=True)
            (tool_directory / f"{tool}.exe").write_bytes(f"{tool} fixture".encode())
        (self.runtime_data / "inventory.yaml").write_text(
            "installation:\\n  secret: must-not-be-packaged\\n", encoding="utf-8"
        )
        (self.runtime_data / "staging").mkdir()
        (self.runtime_data / "staging" / "temporary.zip").write_bytes(b"temporary")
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
                "--runtime-data", str(self.runtime_data),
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
            self.assertIn("Arduino IDE Portable/data/Sketchbook/libraries/", names)
            self.assertIn("Arduino IDE Portable/data/Sketchbook/hardware/", names)
            self.assertIn("Arduino IDE Portable/data/Arduino15/package_index.json", names)
            self.assertIn("Arduino IDE Portable/data/Arduino15/library_index.json", names)
            self.assertIn(
                "Arduino IDE Portable/data/Arduino15/packages/builtin/tools/"
                "serial-discovery/1.0.0/serial-discovery.exe",
                names,
            )
            self.assertNotIn("Arduino IDE Portable/data/Arduino15/inventory.yaml", names)
            self.assertNotIn(
                "Arduino IDE Portable/data/Arduino15/staging/temporary.zip", names
            )
            self.assertIn("Arduino IDE Portable/ArduinoIDE-LICENSE.txt", names)
            # The fixture places the Electron entry at the package root, so the
            # bootstrap is copied beside it rather than under resources/.
            bootstrap_name = "Arduino IDE Portable/portable-bootstrap.js"
            self.assertIn(bootstrap_name, names)
            self.assertEqual(
                archive.read("Arduino IDE Portable/data/arduino-cli-path.txt"),
                b"resources/arduino-cli.exe\n",
            )
            electron = archive.read("Arduino IDE Portable/arduino-ide-electron-main.js").decode()
            backend = archive.read("Arduino IDE Portable/src-gen/backend/main.js").decode()
            generated_electron = archive.read("Arduino IDE Portable/src-gen/backend/electron-main.js").decode()
            lib_backend = archive.read("Arduino IDE Portable/lib/backend/main.js").decode()
            lib_electron = archive.read("Arduino IDE Portable/lib/backend/electron-main.js").decode()
            self.assertIn("require(\"./portable-bootstrap.js\")", electron)
            self.assertIn("require(\"../../portable-bootstrap.js\")", backend)
            self.assertIn("require(\"../../portable-bootstrap.js\")", generated_electron)
            self.assertIn("require(\"../../portable-bootstrap.js\")", lib_backend)
            self.assertIn("require(\"../../portable-bootstrap.js\")", lib_electron)
            self.assertFalse(any(name.endswith("Download-ArduinoIDE.ps1") for name in names))
            self.assertIsNone(archive.testzip())

    def test_rejects_wrong_hash(self) -> None:
        result = self.run_packager(expected_hash="0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.output.exists())

    def test_rejects_incomplete_builtin_tools(self) -> None:
        executable = (
            self.runtime_data / "packages" / "builtin" / "tools"
            / "serial-discovery" / "1.0.0" / "serial-discovery.exe"
        )
        executable.unlink()
        result = self.run_packager()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("serial-discovery", result.stdout + result.stderr)
        self.assertFalse(self.output.exists())

    def test_rejects_path_traversal(self) -> None:
        unsafe = self.root / "unsafe.zip"
        with zipfile.ZipFile(unsafe, "w") as archive:
            archive.writestr("../escape.txt", b"must not escape")
        result = self.run_packager(archive=unsafe)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root / "escape.txt").exists())

    def test_rejects_missing_or_ambiguous_bundled_cli(self) -> None:
        cases = (
            ("missing", ()),
            ("duplicate", ("resources/arduino-cli.exe", "second/arduino-cli.exe")),
        )
        for label, cli_paths in cases:
            with self.subTest(case=label):
                invalid = self.root / f"{label}-cli.zip"
                with zipfile.ZipFile(invalid, "w") as archive:
                    archive.writestr("wrapper/Arduino IDE.exe", b"official executable fixture")
                    for cli_path in cli_paths:
                        archive.writestr(f"wrapper/{cli_path}", b"cli fixture")
                    archive.writestr("wrapper/resources/icon.png", b"icon fixture")
                    archive.writestr(
                        "wrapper/arduino-ide-electron-main.js",
                        b"'use strict';\n",
                    )
                    archive.writestr(
                        "wrapper/src-gen/backend/main.js",
                        b"'use strict';\n",
                    )
                result = self.run_packager(archive=invalid)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("arduino-cli.exe", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
