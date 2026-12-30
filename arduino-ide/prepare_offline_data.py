#!/usr/bin/env python3
"""Prepare official Arduino CLI indexes and builtin tools for an offline ZIP.

This is a build-time helper, not part of the portable runtime. It runs the
bundled Windows CLI once with network access and writes an isolated Arduino15
 directory. The resulting directory is copied by package_offline.py; no network
access is needed when the resulting offline archive is used.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from package_offline import (
    OFFICIAL_SHA256,
    OFFICIAL_SIZE,
    REQUIRED_BUILTIN_TOOLS,
    extract_official,
    payload_root,
    sha256,
)


def yaml_quote(value: Path) -> str:
    return "'" + str(value).replace("'", "''") + "'"


def run_cli(cli: Path, config: Path, arguments: list[str], env: dict[str, str]) -> None:
    command = [str(cli), *arguments, "--config-file", str(config)]
    result = subprocess.run(
        command,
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


def validate_runtime_data(data: Path) -> None:
    for name in ("package_index.json", "library_index.json"):
        if not (data / name).is_file():
            raise RuntimeError(f"CLI preparation did not create {name}")
    try:
        index = json.loads((data / "package_index.json").read_text(encoding="utf-8"))
        library_index = json.loads((data / "library_index.json").read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise RuntimeError(f"CLI preparation created an invalid CLI index: {error}") from error
    if not isinstance(index, dict) or not isinstance(index.get("packages"), list):
        raise RuntimeError("Downloaded package index has an invalid packages list")
    if not isinstance(library_index, dict) or not isinstance(library_index.get("libraries"), list):
        raise RuntimeError("Downloaded library index has an invalid libraries list")
    builtin = next(
        (item for item in index.get("packages", [])
         if isinstance(item, dict) and item.get("name") == "builtin"),
        None,
    )
    if builtin is None:
        raise RuntimeError("Downloaded package index has no builtin package")
    indexed = {
        item.get("name") for item in builtin.get("tools", [])
        if isinstance(item, dict)
    }
    missing = set(REQUIRED_BUILTIN_TOOLS) - indexed
    if missing:
        raise RuntimeError(
            "Downloaded package index lacks builtin tools: " + ", ".join(sorted(missing))
        )
    for tool in REQUIRED_BUILTIN_TOOLS:
        tool_root = data / "packages" / "builtin" / "tools" / tool
        executables = [
            path for path in tool_root.glob(f"*/{tool}.exe") if path.is_file()
        ] if tool_root.is_dir() else []
        if not executables:
            raise RuntimeError(f"CLI preparation did not install Windows builtin:{tool}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path,
                        help="Destination Arduino15 directory")
    parser.add_argument("--expected-sha256", default=OFFICIAL_SHA256)
    parser.add_argument("--expected-size", type=int, default=OFFICIAL_SIZE)
    args = parser.parse_args()

    if not args.archive.is_file():
        raise ValueError(f"Official archive is missing: {args.archive}")
    if args.archive.stat().st_size != args.expected_size:
        raise ValueError(f"Unexpected official ZIP size: {args.archive.stat().st_size}")
    actual_hash = sha256(args.archive)
    if actual_hash.casefold() != args.expected_sha256.casefold():
        raise ValueError(f"Official ZIP SHA-256 mismatch: {actual_hash}")

    output = args.output.resolve()
    workspace = output.parent
    data = output
    sketchbook = workspace / "Sketchbook"
    config = workspace / "home" / ".arduinoIDE" / "arduino-cli.yaml"
    downloads = data / "staging"
    builtin_libraries = data / "libraries"
    build_cache = workspace / "build-cache"
    log_file = workspace / "arduino-cli.log"
    for directory in (
        data, downloads, data / "packages", builtin_libraries,
        sketchbook, sketchbook / "libraries", sketchbook / "hardware",
        config.parent, build_cache, workspace / "Temp",
        workspace / "AppData" / "Roaming", workspace / "AppData" / "Local",
    ):
        directory.mkdir(parents=True, exist_ok=True)

    config.write_text(
        "# Build-time offline data preparation; not shipped as user configuration.\n"
        "directories:\n"
        f"  data: {yaml_quote(data)}\n"
        f"  downloads: {yaml_quote(downloads)}\n"
        f"  user: {yaml_quote(sketchbook)}\n"
        "  builtin:\n"
        f"    libraries: {yaml_quote(builtin_libraries)}\n"
        "board_manager:\n"
        "  additional_urls: []\n"
        "build_cache:\n"
        f"  path: {yaml_quote(build_cache)}\n"
        "logging:\n"
        f"  file: {yaml_quote(log_file)}\n"
        "  level: info\n"
        "library:\n"
        "  enable_unsafe_install: false\n"
        "metrics:\n"
        "  enabled: false\n"
        "updater:\n"
        "  enable_notification: false\n",
        encoding="utf-8",
    )

    env = {
        key: value for key, value in os.environ.items()
        if not key.upper().startswith("ARDUINO_")
    }
    env.update({
        "ARDUINO_CONFIG_FILE": str(config),
        "ARDUINO_DIRECTORIES_DATA": str(data),
        "ARDUINO_DATA_DIR": str(data),
        "ARDUINO_DIRECTORIES_DOWNLOADS": str(downloads),
        "ARDUINO_DOWNLOADS_DIR": str(downloads),
        "ARDUINO_DIRECTORIES_USER": str(sketchbook),
        "ARDUINO_SKETCHBOOK_DIR": str(sketchbook),
        "ARDUINO_DIRECTORIES_BUILTIN_LIBRARIES": str(builtin_libraries),
        "ARDUINO_BUILD_CACHE_PATH": str(build_cache),
        "ARDUINO_LOGGING_FILE": str(log_file),
        "ARDUINO_METRICS_ENABLED": "false",
        "ARDUINO_UPDATER_ENABLE_NOTIFICATION": "false",
        "ARDUINO_ENABLE_UNSAFE_LIBRARY_INSTALL": "false",
    })

    with tempfile.TemporaryDirectory(prefix="arduino-offline-prepare-") as temporary:
        staging = Path(temporary)
        extract_official(args.archive, staging)
        root = payload_root(staging)
        cli_matches = [
            path for path in root.rglob("*")
            if path.is_file() and path.name.casefold() == "arduino-cli.exe"
        ]
        if len(cli_matches) != 1:
            raise ValueError(
                f"Expected one bundled arduino-cli.exe, found {len(cli_matches)}"
            )
        cli = cli_matches[0]
        run_cli(cli, config, ["version"], env)
        run_cli(cli, config, ["core", "update-index"], env)
        run_cli(cli, config, ["lib", "update-index"], env)

    validate_runtime_data(data)
    print(f"Prepared offline Arduino CLI data: {data}")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"Offline data preparation failed: {error}", file=sys.stderr)
        raise
