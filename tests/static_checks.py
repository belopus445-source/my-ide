#!/usr/bin/env python3
"""Small dependency-free checks for the ESP32 Studio source tree."""
import hashlib
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    data = json.loads((ROOT / "data/curated-boards.json").read_text(encoding="utf-8"))
    expected = {
        "esp32:esp32:esp32", "esp32:esp32:esp32s3", "esp32:esp32:esp32c3",
        "esp32:esp32:esp32c6", "esp32:esp32:esp32h2", "esp32:esp32:nodemcu-32s",
        "esp32:esp32:esp32wrover", "esp32:esp32:esp32doit-devkit-v1",
        "esp32:esp32:esp32s2",
    }
    assert {board["fqbn"] for board in data["boards"]} == expected
    assert data["core"] == "esp32:esp32"

    arduino = (ROOT / "src/arduino.cpp").read_text(encoding="utf-8")
    install_commands = re.findall(r'L"core", L"install",\s*L"([^"]+)"', arduino)
    assert install_commands == ["esp32:esp32"], install_commands
    for forbidden in ("arduino:avr", "arduino:sam", "arduino:samd", "stm32"):
        assert forbidden not in arduino

    build = (ROOT / "build.ps1").read_text(encoding="utf-8")
    for algorithm in ("SHA256", "Get-FileHash", "ConfirmLargeDownload"):
        assert algorithm in build
    assert "core', 'install', 'esp32:esp32" in build
    assert "$user = Join-Path $data 'user'" in build

    gui = (ROOT / "src/gui.cpp").read_text(encoding="utf-8")
    assert 'settings.data_dir = application_directory / L"arduino15"' in gui
    assert 'config_file_(application_directory_ / "arduino-cli.yaml")' in arduino
    assert 'data_directory / L"user"' in arduino

    nsis = (ROOT / "installer/ESP32Studio.nsi").read_text(encoding="utf-8")
    assert "RequestExecutionLevel user" in nsis
    assert '$LOCALAPPDATA\\Programs\\ESP32Studio' in nsis
    assert "!insertmacro MUI_PAGE_DIRECTORY" in nsis
    assert "ValidateInstallDirectory" in nsis
    assert ".ESP32Studio-install" in nsis
    assert "Section \"Uninstall\"" in nsis
    assert 'RMDir /r "$INSTDIR"' not in nsis
    assert 'SetOutPath "$INSTDIR\\arduino15"' in nsis

    # Verify the pinned hashes against the artifacts used for this build when
    # the optional tools directory is present. They are intentionally ignored
    # by git and are downloaded again by build.ps1 on another machine.
    cli_archive = ROOT / "tools/npm/kidsblock.tgz"
    if cli_archive.exists():
        digest = hashlib.sha256(cli_archive.read_bytes()).hexdigest()
        assert digest == "c8d5c560c4cdcdbad9a4b082defe38d0f49ddfb8cf7ee8da08e951e5c5af2437"
    cli_exe = ROOT / "tools/arduino-cli.exe"
    if cli_exe.exists():
        digest = hashlib.sha256(cli_exe.read_bytes()).hexdigest()
        assert digest == "8f73503f7ac280dc1245b085c4e856c9549eb1e88c2904c777bf229692ee4c39"

    print("static checks: OK")


if __name__ == "__main__":
    main()
