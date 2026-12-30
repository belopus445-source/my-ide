#!/usr/bin/env python3
"""Dependency-free source checks for the separate Arduino IDE installer."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "arduino-ide"


def read(name: str) -> str:
    return (HERE / name).read_text(encoding="utf-8")


def main() -> None:
    nsis = read("ArduinoIDEPortable.nsi")
    assert "RequestExecutionLevel user" in nsis
    assert "!insertmacro MUI_PAGE_DIRECTORY" in nsis
    assert "ValidateInstallDirectory" in nsis
    assert 'CreateDirectory "$INSTDIR"' in nsis
    assert nsis.index('CreateDirectory "$INSTDIR"') < nsis.index("NSISdl::download")
    assert "arduino-ide_2.3.11_Windows_64bit.zip" in nsis
    assert "https://github.com/arduino/arduino-ide/releases/download/2.3.11/" in nsis
    assert "NSISdl::download" in nsis
    assert "Download-ArduinoIDE.ps1" in nsis
    assert "TLS 1.2" in nsis
    assert "Install-ArduinoIDE.ps1" in nsis
    assert "Start-ArduinoIDE.exe" in nsis
    assert 'RMDir /r "$INSTDIR"' not in nsis
    assert "WriteUninstaller" in nsis

    installer = read("Install-ArduinoIDE.ps1")
    digest = "c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544"
    assert digest in installer
    assert installer.index("Get-FileHash") < installer.index("ExtractToDirectory")
    assert "Assert-SafeDirectory" in installer
    assert "ReparsePoint" in installer
    assert "Move-Item" in installer
    assert ".arduino-ide-program-files.txt" in installer
    assert "data" in installer and "Sketchbook" in installer
    assert "catch" in installer and "$MovedNames" in installer

    downloader = read("Download-ArduinoIDE.ps1")
    assert "SecurityProtocolType]::Tls12" in downloader
    assert "Get-FileHash" in downloader
    assert "return" in downloader

    launcher = read("Start-ArduinoIDE.cpp")
    for variable in (
        "HOME", "USERPROFILE", "HOMEDRIVE", "HOMEPATH", "APPDATA",
        "LOCALAPPDATA", "TEMP", "TMP", "ARDUINO_CONFIG_FILE",
        "ARDUINO_DIRECTORIES_DATA", "ARDUINO_DIRECTORIES_DOWNLOADS",
        "ARDUINO_DIRECTORIES_USER", "ARDUINO_BUILD_CACHE_PATH",
        "ARDUINO_LOGGING_FILE", "THEIA_CONFIG_DIR",
    ):
        assert f'L"{variable}"' in launcher, variable
    assert "--electronUserData" in launcher
    assert "--user-data-dir=" in launcher
    assert "CreateProcessW" in launcher
    assert "quote_argument" in launcher
    assert "arduino-cli.yaml" in launcher

    manifest = read("app.manifest")
    assert "longPathAware" in manifest
    assert "asInvoker" in manifest
    build = read("build-installer.ps1")
    assert "x86_64-windows-gnu" in build
    assert "resources.rc" in build
    assert "build.ps1" not in build

    uninstaller = read("Uninstall-ArduinoIDE.ps1")
    assert "[switch]$DeleteData" in uninstaller
    assert "Assert-InsideRoot" in uninstaller
    assert "IsPathRooted" in uninstaller
    assert "if ($DeleteData)" in uninstaller
    assert "Get-Process" in uninstaller

    gitignore = (ROOT / ".gitignore").read_text(encoding="utf-8")
    assert "ArduinoIDE-Portable-Setup.exe" in gitignore
    print("Arduino IDE installer static checks: OK")


if __name__ == "__main__":
    main()
