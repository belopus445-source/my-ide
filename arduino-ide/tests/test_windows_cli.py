#!/usr/bin/env python3
"""Exercise the bundled Windows CLI against an extracted portable data tree.

Run on Windows with the official arduino-cli.exe. All subprocess output is
captured with Python, avoiding Windows PowerShell 5.1 native-stderr semantics.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile


REQUIRED_TOOLS = ("serial-discovery", "mdns-discovery", "serial-monitor")


def yaml_quote(value: Path) -> str:
    return "'" + str(value).replace("'", "''") + "'"


def snapshot(root: Path) -> dict[str, tuple[str, int, int]]:
    result: dict[str, tuple[str, int, int]] = {}
    if not root.is_dir():
        return result
    for directory, dirnames, filenames in os.walk(root):
        dirnames.sort()
        filenames.sort()
        current = Path(directory)
        for name in filenames:
            path = current / name
            try:
                stat = path.stat()
                result[str(path.relative_to(root))] = ("file", stat.st_size, stat.st_mtime_ns)
            except OSError:
                result[str(path.relative_to(root))] = ("unreadable", -1, -1)
        for name in dirnames:
            path = current / name
            result[str(path.relative_to(root)) + "/"] = ("directory", 0, 0)
    return result


def profile_snapshot(profile: Path | None) -> dict[str, tuple[str, int, int]]:
    if profile is None:
        return {}
    roots = [
        profile / ".arduinoIDE",
        profile / "Documents" / "Arduino",
        profile / "AppData" / "Roaming" / "Arduino IDE",
        profile / "AppData" / "Roaming" / "arduino-ide",
        profile / "AppData" / "Local" / "Arduino15",
        profile / "AppData" / "Local" / "Arduino IDE",
    ]
    combined: dict[str, tuple[str, int, int]] = {}
    for root in roots:
        for name, value in snapshot(root).items():
            combined[str(root.relative_to(profile)) + "/" + name] = value
    return combined


def run_cli(cli: Path, config: Path, arguments: list[str], env: dict[str, str], cwd: Path):
    command = [str(cli), *arguments, "--config-file", str(config)]
    result = subprocess.run(
        command,
        cwd=cwd,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )
    if result.stdout:
        print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
    if result.returncode != 0:
        raise RuntimeError(
            f"arduino-cli {' '.join(arguments)} failed with exit code {result.returncode}"
        )
    if "Error initializing instance" in result.stdout:
        raise RuntimeError(
            f"arduino-cli {' '.join(arguments)} reported an instance initialization error"
        )
    return result.stdout


def make_library_zip(path: Path, name: str) -> None:
    properties = f"""name={name}
version=1.0.0
author=Test
maintainer=Test
sentence=Portable path test
paragraph=Portable path test
category=Other
url=https://example.invalid
architectures=*
"""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        # A single top-level directory is required by Arduino CLI's ZIP installer.
        archive.writestr(f"{name}/library.properties", properties)
        archive.writestr(f"{name}/src/{name}.h", "#pragma once\n")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli", required=True, type=Path)
    parser.add_argument("--data", required=True, type=Path,
                        help="Extracted portable data directory")
    parser.add_argument("--work", required=True, type=Path)
    args = parser.parse_args()
    cli = args.cli.resolve()
    data = args.data.resolve()
    work = args.work.resolve()
    if not cli.is_file():
        raise ValueError(f"Bundled CLI is missing: {cli}")
    arduino_data = data / "Arduino15"
    sketchbook = data / "Sketchbook"
    config = data / "home" / ".arduinoIDE" / "arduino-cli.yaml"
    for name in ("package_index.json", "library_index.json"):
        if not (arduino_data / name).is_file():
            raise ValueError(f"Packaged offline index is missing: {arduino_data / name}")
    for tool in REQUIRED_TOOLS:
        tool_root = arduino_data / "packages" / "builtin" / "tools" / tool
        if not any(tool_root.glob(f"*/{tool}.exe")):
            raise ValueError(f"Packaged Windows builtin tool is missing: {tool}")

    for directory in (
        data, arduino_data, arduino_data / "staging", arduino_data / "libraries",
        arduino_data / "packages", sketchbook, sketchbook / "libraries",
        sketchbook / "hardware", config.parent, data / "build-cache",
        data / "Temp", data / "AppData" / "Roaming", data / "AppData" / "Local",
        work,
    ):
        directory.mkdir(parents=True, exist_ok=True)
    # SHGetKnownFolderPath checks these exact known-folder paths. Merely
    # redirecting USERPROFILE to a nonexistent directory makes the CLI emit
    # warnings even when explicit directories.* settings are correct.
    for relative in ("AppData/Local", "AppData/Roaming", "AppData/LocalLow", "Documents"):
        (work / "outside-profile" / relative).mkdir(parents=True, exist_ok=True)

    # Start with stale external managed paths and unrelated settings that must
    # survive the CLI's config-set operations.
    config.write_text(
        "directories:\n"
        "  data: 'C:\\Users\\Outside\\Arduino15'\n"
        "  user: 'C:\\Users\\Outside\\Documents\\Arduino'\n"
        "board_manager:\n"
        "  additional_urls:\n"
        "    - https://example.invalid/package_index.json\n"
        "sketch:\n"
        "  always_export_binaries: true\n",
        encoding="utf-8",
    )

    real_profile = Path(os.environ["USERPROFILE"]) if os.environ.get("USERPROFILE") else None
    before_profile = profile_snapshot(real_profile)
    outside = work / "outside-profile"
    outside.mkdir(parents=True, exist_ok=True)
    before_outside = snapshot(outside)

    env = os.environ.copy()
    for key in list(env):
        if key.upper().startswith("ARDUINO_"):
            del env[key]
    env.update({
        "HOME": str(outside),
        "USERPROFILE": str(outside),
        "APPDATA": str(outside / "AppData" / "Roaming"),
        "LOCALAPPDATA": str(outside / "AppData" / "Local"),
        "TEMP": str(data / "Temp"),
        "TMP": str(data / "Temp"),
        "TMPDIR": str(data / "Temp"),
        "XDG_CONFIG_HOME": str(outside / "AppData" / "Roaming"),
        "XDG_CACHE_HOME": str(outside / "AppData" / "Local"),
        "XDG_DATA_HOME": str(outside / "AppData" / "Roaming"),
        "ARDUINO_CONFIG_FILE": str(config),
        "ARDUINO_DIRECTORIES_DATA": str(arduino_data),
        "ARDUINO_DATA_DIR": str(arduino_data),
        "ARDUINO_DIRECTORIES_DOWNLOADS": str(arduino_data / "staging"),
        "ARDUINO_DOWNLOADS_DIR": str(arduino_data / "staging"),
        "ARDUINO_DIRECTORIES_USER": str(sketchbook),
        "ARDUINO_SKETCHBOOK_DIR": str(sketchbook),
        "ARDUINO_DIRECTORIES_BUILTIN_LIBRARIES": str(arduino_data / "libraries"),
        "ARDUINO_BUILD_CACHE_PATH": str(data / "build-cache"),
        "ARDUINO_LOGGING_FILE": str(data / "arduino-cli.log"),
        "ARDUINO_METRICS_ENABLED": "false",
        "ARDUINO_UPDATER_ENABLE_NOTIFICATION": "false",
        # ZIP installation is explicitly an unsafe operation in Arduino CLI;
        # enable it only for this isolated test process, not in the shipped YAML.
        "ARDUINO_ENABLE_UNSAFE_LIBRARY_INSTALL": "true",
        "THEIA_CONFIG_DIR": str(config.parent),
    })
    if os.name == "nt":
        drive, tail = os.path.splitdrive(str(outside))
        env["HOMEDRIVE"] = drive
        env["HOMEPATH"] = tail

    settings = [
        ("directories.data", arduino_data),
        ("directories.downloads", arduino_data / "staging"),
        ("directories.user", sketchbook),
        ("directories.builtin.libraries", arduino_data / "libraries"),
        ("build_cache.path", data / "build-cache"),
        ("logging.file", data / "arduino-cli.log"),
        ("metrics.enabled", "false"),
        ("updater.enable_notification", "false"),
        ("library.enable_unsafe_install", "false"),
    ]
    for key, value in settings:
        run_cli(cli, config, ["config", "set", key, str(value)], env, work)

    first_zip = work / "PortableTestLib.zip"
    make_library_zip(first_zip, "PortableTestLib")
    first_output = run_cli(
        cli, config, ["lib", "install", "--zip-path", str(first_zip)], env, work
    )
    first_installed = sketchbook / "libraries" / "PortableTestLib" / "library.properties"
    if not first_installed.is_file():
        raise RuntimeError(f"Library was not installed in portable Sketchbook: {first_installed}")
    if "Downloading missing tool" in first_output or "Updating index:" in first_output:
        raise RuntimeError("Offline library install attempted an index or builtin-tool download")

    builtin_output = run_cli(
        cli, config, ["config", "get", "directories.builtin.libraries"], env, work
    ).strip()
    expected_builtin_libraries = str(arduino_data / "libraries")
    # Some Windows CLI versions print known-folder warnings without a newline;
    # the requested value is still the final output token. Accept the YAML and
    # JSON quoting forms, but do not hide an initialization error (run_cli
    # already rejects those).
    value_forms = {
        expected_builtin_libraries,
        "'" + expected_builtin_libraries.replace("'", "''") + "'",
        json.dumps(expected_builtin_libraries),
    }
    if not any(builtin_output.endswith(value) for value in value_forms):
        raise RuntimeError(f"Unexpected built-in libraries path: {builtin_output}")

    second_zip = work / "PortableUserTestLib.zip"
    make_library_zip(second_zip, "PortableUserTestLib")
    second_output = run_cli(
        cli, config, ["lib", "install", "--zip-path", str(second_zip)], env, work
    )
    second_installed = sketchbook / "libraries" / "PortableUserTestLib" / "library.properties"
    if not second_installed.is_file():
        raise RuntimeError(f"Second library was not installed in portable Sketchbook: {second_installed}")
    if "Downloading missing tool" in second_output or "Updating index:" in second_output:
        raise RuntimeError("Second offline library install attempted a download")

    text = config.read_text(encoding="utf-8")
    if "C:\\Users\\Outside" in text:
        raise RuntimeError("An old external directories value remains in the config")
    if "https://example.invalid/package_index.json" not in text:
        raise RuntimeError("Unrelated board_manager URL was not preserved")
    if "always_export_binaries: true" not in text:
        raise RuntimeError("Unrelated sketch setting was not preserved")
    if not (arduino_data / "inventory.yaml").is_file():
        raise RuntimeError("CLI did not create portable inventory.yaml")

    after_profile = profile_snapshot(real_profile)
    if before_profile != after_profile:
        raise RuntimeError("CLI changed files in the real external Arduino profile")
    if before_outside != snapshot(outside):
        raise RuntimeError("CLI wrote outside the portable data tree into the redirected profile")
    print("Bundled Windows CLI portable-path test: OK")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"Windows CLI portable-path test failed: {error}", file=sys.stderr)
        raise
