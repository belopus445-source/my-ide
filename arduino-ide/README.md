# Separate Arduino IDE 2.x installer

This directory adds an **online Windows x64 installer for official Arduino IDE
2.3.11**. It is independent of ESP32 Studio: do not replace or rebuild
`ESP32Studio-Setup.exe` when working on this installer.

## What gets installed

- The official `arduino-ide_2.3.11_Windows_64bit.zip` payload is downloaded from
  the Arduino GitHub release on the target PC.
- The installer requires SHA-256
  `c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544`
  before extraction. The payload is not embedded in the small NSIS bootstrap.
- The user selects a new, empty installation directory. The default is
  `%LOCALAPPDATA%\Programs\Arduino IDE Portable`.
- `Start-ArduinoIDE.exe` is the recommended shortcut target. It sets the
  home, Electron, CLI, cache and temporary paths below the selected directory's
  `data` folder and passes both `--user-data-dir` (early Chromium/Theia state)
  and `--electronUserData` to the official executable. The installer also
  copies `portable-bootstrap.js`, records the bundled CLI path and injects the
  bootstrap into the official Electron/backend JavaScript entry points.

See `ArduinoIDE-Portable-README.txt` for the complete layout and the Windows
verification checklist. This is a launcher around the official release, not a
third-party portable fork. The official Windows runtime has not been executed
in this Linux sandbox, so strict containment is not claimed as verified yet.

## Offline archive through GitHub Actions

`.github/workflows/arduino-ide-offline.yml` builds a self-contained Windows x64
ZIP on a GitHub runner. It downloads the official release ZIP from the `с`
release in this repository, verifies its size and SHA-256, builds the launcher,
prepares official CLI indexes and built-in Windows tools in a separate build-time
staging directory, runs the packager and Node bootstrap tests, exercises the
bundled Arduino CLI on Windows from the actual packaged ZIP (including local
library installs into both portable library folders), smoke-tests the packaged
launcher, and only then uploads both an Actions artifact and a release asset named
`ArduinoIDE-Portable-2.3.11-Windows-x64.zip`.

The workflow can also be started manually with **Actions → Arduino IDE offline
portable → Run workflow**. Network access is used only while building: the
official release, Zig, CLI indexes and built-in tools are fetched into a separate
staging area. The resulting archive contains the Arduino IDE program,
`Start-ArduinoIDE.exe`, official indexes and built-in Windows discovery/monitor
tools, but **not ESP32 cores, toolchains or user libraries**. Installing those
additional packages may still require internet access; see
`ArduinoIDE-Portable-OFFLINE-README.txt` for the offline layout and limitation.
The online installer remains a separate path and does not use this offline
runtime-data staging directory.

The launcher normalizes the managed paths in `data/home/.arduinoIDE/arduino-cli.yaml`
on every start with the bundled official `arduino-cli config set`. This is
intentional: an existing YAML file from a non-portable launch can otherwise keep
pointing Library Manager at `Documents\Arduino\libraries` on C:. Always launch
`Start-ArduinoIDE.exe`, not the official `Arduino IDE.exe` directly. User
libraries belong in `data\Sketchbook\libraries`. The packaged
`portable-bootstrap.js` is loaded before the official Electron and backend
entry points so `os.homedir()` and the CLI daemon use the same portable paths.
`data\portable-paths.json` records the resolved paths for runtime diagnostics.

## Build on Windows

Requirements: Windows 10/11 x64, PowerShell 5.1+, Zig and NSIS. The script uses
the repository's cached tools when present, or commands on `PATH`:

```powershell
powershell -ExecutionPolicy Bypass -File .\arduino-ide\build-installer.ps1 `
  -ZigPath .\tools\pylibs\ziglang\zig.exe `
  -MakensisPath .\tools\nsis\package\Bin\makensis.exe
```

The outputs are:

- `build\arduino-ide\Start-ArduinoIDE.exe`
- `ArduinoIDE-Portable-Setup.exe`

The build script does not download Arduino IDE and does not invoke the ESP32
Studio build. The resulting installer downloads the official 208,049,500-byte
ZIP when run; allow approximately 1 GiB free space for download and extraction.

For a Linux cross-build, the equivalent commands are:

```sh
mkdir -p build/arduino-ide
tools/pylibs/ziglang/zig rc /:target X64 /fo build/arduino-ide/resources.o \
  arduino-ide/resources.rc
tools/pylibs/ziglang/zig c++ -std=c++17 -target x86_64-windows-gnu -O2 -s \
  arduino-ide/Start-ArduinoIDE.cpp build/arduino-ide/resources.o \
  -o build/arduino-ide/Start-ArduinoIDE.exe -lshell32 -luser32
NSISDIR="$PWD/tools/nsis/package" \
  tools/nsis/package/linux-x64/makensis arduino-ide/ArduinoIDEPortable.nsi
```

## Checks still required on a clean Windows PC

1. Run the installer and confirm the selected directory is used, including a
   path containing spaces and non-ASCII characters.
2. Launch through the Start Menu shortcut, not by running `Arduino IDE.exe`
   directly. Install a core and compile a sketch; inspect `data\Arduino15`,
   `data\Sketchbook`, `data\build-cache`, Electron and log locations.
3. Compare `%USERPROFILE%`, `%APPDATA%`, `%LOCALAPPDATA%` and temp directories
   before and after the first launch. Investigate any new files outside the
   selected folder before calling the layout strictly portable.
4. Test uninstall both with data preserved and with data deleted, including a
   running-background-process case.

The official ZIP could not be downloaded in the sandbox because the release
asset redirect host is blocked. NSIS compilation and Windows x64 launcher
compilation are local build checks, not a Windows runtime test.
