#!/usr/bin/env python3
"""Build a self-contained Arduino IDE portable ZIP from an official release ZIP.

The script performs no network access. The caller must provide the official
Windows archive, the already compiled Windows x64 launcher, and a prepared
Arduino15 directory containing official indexes and installed builtin tools.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import tempfile
import zipfile

OFFICIAL_SHA256 = "c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544"
OFFICIAL_SIZE = 208_049_500
PACKAGE_FOLDER = "Arduino IDE Portable"
RESERVED_NAMES = {
    "data",
    "sketchbook",
    ".arduino-ide-portable-install",
    ".arduino-ide-program-files.txt",
}
DATA_DIRECTORIES = (
    "data",
    "data/home",
    "data/home/.arduinoIDE",
    "data/app-data",
    "data/Arduino15",
    "data/Arduino15/packages",
    "data/Arduino15/staging",
    "data/Arduino15/libraries",
    "data/Sketchbook",
    "data/Sketchbook/libraries",
    "data/Sketchbook/hardware",
    "data/build-cache",
    "data/logs",
    "data/Temp",
    "data/AppData/Roaming",
    "data/AppData/Local",
)
RUNTIME_INDEX_FILES = (
    "package_index.json",
    "package_index.json.sig",
    "library_index.json",
    "library_index.json.sig",
)
REQUIRED_BUILTIN_TOOLS = ("serial-discovery", "mdns-discovery", "serial-monitor")


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def checked_archive_entries(archive: zipfile.ZipFile) -> None:
    """Reject path traversal and symlinks before extracting an untrusted ZIP."""
    seen: set[str] = set()
    for info in archive.infolist():
        name = info.filename
        # Official Arduino ZIPs use POSIX separators. Reject backslashes too:
        # on Windows they could otherwise hide a traversal in extraction.
        if "\\" in name:
            raise ValueError(f"Backslash ZIP entry is not allowed: {name}")
        pure = PurePosixPath(name)
        if pure.is_absolute() or not pure.parts or ".." in pure.parts:
            raise ValueError(f"Unsafe ZIP entry: {name}")
        if pure.parts[0].endswith(":") or name.startswith(("\\", "\\\\")):
            raise ValueError(f"Unsafe ZIP entry: {name}")
        # Unix symlink mode is 0o120000 in the high 16 bits of external_attr.
        if (info.external_attr >> 16) & 0o170000 == 0o120000:
            raise ValueError(f"Symlink ZIP entry is not allowed: {name}")
        normalized = name.replace("\\", "/").casefold().rstrip("/")
        if normalized in seen:
            raise ValueError(f"Duplicate ZIP entry: {name}")
        seen.add(normalized)


def extract_official(archive_path: Path, destination: Path) -> None:
    with zipfile.ZipFile(archive_path) as archive:
        checked_archive_entries(archive)
        archive.extractall(destination)
    for path in destination.rglob("*"):
        if path.is_symlink():
            raise ValueError(f"Symlink found after extraction: {path}")


def payload_root(staging: Path) -> Path:
    executables = [
        path for path in staging.rglob("*")
        if path.is_file() and path.name.casefold() == "arduino ide.exe"
    ]
    if len(executables) != 1:
        raise ValueError(f"Expected exactly one Arduino IDE.exe, found {len(executables)}")
    root = executables[0].parent
    top = list(staging.iterdir())
    if root != staging:
        if len(top) != 1 or not top[0].is_dir() or top[0] != root:
            raise ValueError("Unknown Arduino IDE ZIP layout: files are split across folders")
        root = top[0]
    reserved = [item.name for item in root.iterdir() if item.name.casefold() in RESERVED_NAMES]
    if reserved:
        raise ValueError(f"Official archive contains reserved entries: {reserved}")
    return root


def copy_payload(source: Path, destination: Path) -> None:
    destination.mkdir(parents=True)
    for item in source.iterdir():
        target = destination / item.name
        if target.exists():
            raise ValueError(f"Destination already exists: {target}")
        shutil.move(str(item), str(target))


def _one_file(root: Path, predicate, description: str) -> Path:
    matches = [path for path in root.rglob("*") if path.is_file() and predicate(path)]
    if len(matches) != 1:
        raise ValueError(f"Expected exactly one {description}, found {len(matches)}")
    return matches[0]


def copy_runtime_data(runtime_data: Path, package: Path) -> None:
    """Copy the offline CLI indexes and installed built-in tools.

    The preparation step runs the official CLI once with network access. Only
    this small, explicit subset is allowed into the deliverable: inventory.yaml
    contains a per-installation secret, while staging and downloads can contain
    absolute build-machine paths and large temporary archives.
    """
    if not runtime_data.is_dir():
        raise ValueError(f"Offline CLI runtime data is missing: {runtime_data}")
    for path in runtime_data.rglob("*"):
        if path.is_symlink():
            raise ValueError(f"Symlink in offline CLI runtime data: {path}")

    for name in ("package_index.json", "library_index.json"):
        if not (runtime_data / name).is_file():
            raise ValueError(f"Offline CLI runtime data is missing {name}")
    try:
        package_index = json.loads((runtime_data / "package_index.json").read_text(encoding="utf-8"))
        library_index = json.loads((runtime_data / "library_index.json").read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise ValueError(f"Invalid offline CLI index: {error}") from error
    if not isinstance(package_index, dict) or not isinstance(package_index.get("packages"), list):
        raise ValueError("Offline package index has an invalid packages list")
    if not isinstance(library_index, dict) or not isinstance(library_index.get("libraries"), list):
        raise ValueError("Offline library index has an invalid libraries list")
    builtin = next(
        (item for item in package_index.get("packages", [])
         if isinstance(item, dict) and item.get("name") == "builtin"),
        None,
    )
    if builtin is None:
        raise ValueError("Offline package index has no builtin package")
    indexed_tools = {
        item.get("name") for item in builtin.get("tools", [])
        if isinstance(item, dict)
    }
    missing_index_entries = set(REQUIRED_BUILTIN_TOOLS) - indexed_tools
    if missing_index_entries:
        raise ValueError(
            "Offline package index is missing builtin tools: "
            + ", ".join(sorted(missing_index_entries))
        )

    tools_root = runtime_data / "packages" / "builtin" / "tools"
    if not tools_root.is_dir():
        raise ValueError(f"Offline built-in tools are missing: {tools_root}")
    for tool in REQUIRED_BUILTIN_TOOLS:
        tool_root = tools_root / tool
        executables = [
            path for path in tool_root.rglob(f"{tool}.exe")
            if path.is_file()
        ] if tool_root.is_dir() else []
        if not executables:
            raise ValueError(f"Offline Windows executable is missing for builtin:{tool}")

    destination = package / "data" / "Arduino15"
    destination.mkdir(parents=True, exist_ok=True)
    for name in RUNTIME_INDEX_FILES:
        source = runtime_data / name
        if source.is_file():
            shutil.copy2(source, destination / name)
    shutil.copytree(tools_root, destination / "packages" / "builtin" / "tools",
                    dirs_exist_ok=True)


def _require_path(entry: Path, bootstrap: Path) -> str:
    relative = os.path.relpath(bootstrap, entry.parent).replace(os.sep, "/")
    if not relative.startswith("."):
        relative = "./" + relative
    return relative


def _initial_directive_end(text: str) -> int:
    """Return the end of a leading use-strict directive, if present.

    Webpack bundles can contain many nested use-strict directives. Only inspect
    the leading comments/whitespace so an injection can never land in a module
    function or otherwise change which code runs first.
    """
    position = 1 if text.startswith("\ufeff") else 0
    if text.startswith("#!", position):
        newline = text.find("\n", position)
        position = len(text) if newline < 0 else newline + 1
    while True:
        while position < len(text) and text[position].isspace():
            position += 1
        if text.startswith("//", position):
            newline = text.find("\n", position)
            position = len(text) if newline < 0 else newline + 1
            continue
        if text.startswith("/*", position):
            end = text.find("*/", position + 2)
            if end < 0:
                return position
            position = end + 2
            continue
        break
    for directive in ("'use strict';", '"use strict";', "'use strict'", '"use strict"'):
        if text.startswith(directive, position):
            return position + len(directive)
    return position


def _inject_bootstrap(entry: Path, bootstrap: Path) -> None:
    """Load the bootstrap before any official Arduino module is imported."""
    text = entry.read_text(encoding="utf-8")
    marker = "Arduino IDE portable bootstrap"
    if marker in text:
        return
    statement = f"require({json.dumps(_require_path(entry, bootstrap))});"
    injection = f"// {marker}\n{statement}\n"
    position = _initial_directive_end(text)
    entry.write_text(text[:position] + injection + text[position:], encoding="utf-8")


def inject_portable_bootstrap(package: Path, bootstrap_source: Path) -> None:
    """Patch only the small official entry points, not the IDE binaries.

    Arduino IDE 2.3.11 ships generated sources under src-gen and the actual
    webpack runtime bundles under lib/backend. The source-only
    arduino-ide-backend-main.js is not necessarily present in the ZIP, so
    handle all of these entry forms and fail closed if no backend exists.
    """
    if not bootstrap_source.is_file():
        raise ValueError(f"Portable bootstrap is missing: {bootstrap_source}")
    electron_entry = _one_file(
        package,
        lambda path: path.name.casefold() == "arduino-ide-electron-main.js",
        "official Electron entry point",
    )
    electron_entries = [electron_entry]
    electron_entries.extend(
        path for path in package.rglob("*")
        if path.is_file()
        and path.name.casefold() == "electron-main.js"
        and path.parent.name.casefold() == "backend"
        and path.parent.parent.name.casefold() in {"lib", "src-gen"}
    )
    backend_entries = [
        path for path in package.rglob("*")
        if path.is_file() and (
            path.name.casefold() == "arduino-ide-backend-main.js"
            or (
                path.name.casefold() == "main.js"
                and path.parent.name.casefold() == "backend"
                and path.parent.parent.name.casefold() in {"lib", "src-gen"}
            )
        )
    ]
    if not backend_entries:
        raise ValueError("Official Arduino IDE backend entry point was not found")

    bootstrap = electron_entry.parent / "portable-bootstrap.js"
    if bootstrap.exists():
        raise ValueError(f"Official archive already contains {bootstrap.name}")
    shutil.copy2(bootstrap_source, bootstrap)
    for entry in electron_entries + backend_entries:
        _inject_bootstrap(entry, bootstrap)


def add_directory_entries(archive: zipfile.ZipFile, root: Path) -> None:
    for relative in DATA_DIRECTORIES:
        directory = root.joinpath(*relative.split("/"))
        directory.mkdir(parents=True, exist_ok=True)
        archive.write(directory, (Path(PACKAGE_FOLDER) / relative).as_posix().rstrip("/") + "/")


def build_archive(
    official_zip: Path,
    launcher: Path,
    readme: Path,
    license_file: Path,
    output: Path,
    expected_sha256: str,
    expected_size: int,
    bootstrap: Path | None = None,
    runtime_data: Path | None = None,
) -> None:
    if bootstrap is None:
        bootstrap = Path(__file__).with_name("portable-bootstrap.js")
    if runtime_data is None:
        raise ValueError("Offline CLI runtime data is required for a self-contained archive")
    if not official_zip.is_file() or not launcher.is_file():
        raise ValueError("Official ZIP and launcher must both be files")
    if official_zip.stat().st_size != expected_size:
        raise ValueError(f"Unexpected official ZIP size: {official_zip.stat().st_size}")
    actual_hash = sha256(official_zip)
    if actual_hash.casefold() != expected_sha256.casefold():
        raise ValueError(f"SHA-256 mismatch: expected {expected_sha256}, got {actual_hash}")

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="arduino-ide-offline-") as temporary:
        temp = Path(temporary)
        staging = temp / "extracted"
        staging.mkdir()
        extract_official(official_zip, staging)
        source = payload_root(staging)
        package = temp / PACKAGE_FOLDER
        copy_payload(source, package)
        cli_matches = [
            path for path in package.rglob("*")
            if path.is_file() and path.name.casefold() == "arduino-cli.exe"
        ]
        if len(cli_matches) != 1:
            raise ValueError(
                f"Expected one official arduino-cli.exe in package, found {len(cli_matches)}"
            )
        (package / "data").mkdir(parents=True, exist_ok=True)
        (package / "data" / "arduino-cli-path.txt").write_bytes(
            (cli_matches[0].relative_to(package).as_posix() + "\n").encode("utf-8")
        )
        copy_runtime_data(runtime_data, package)
        inject_portable_bootstrap(package, bootstrap)
        shutil.copy2(launcher, package / "Start-ArduinoIDE.exe")
        shutil.copy2(readme, package / "ArduinoIDE-Portable-README.txt")
        shutil.copy2(license_file, package / "ArduinoIDE-LICENSE.txt")
        (package / "OFFLINE-SOURCE-SHA256.txt").write_text(
            f"Arduino IDE 2.3.11 official Windows ZIP SHA-256: {actual_hash}\n",
            encoding="utf-8",
        )

        # Deflate the extracted payload so the deliverable stays within normal
        # GitHub artifact/release size limits. The source ZIP is still checked
        # before extraction; recompression does not change the program bytes.
        with zipfile.ZipFile(
            output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6
        ) as archive:
            add_directory_entries(archive, package)
            for path in sorted(package.rglob("*")):
                if path.is_dir():
                    continue
                relative = path.relative_to(package)
                archive.write(path, (Path(PACKAGE_FOLDER) / relative).as_posix())

    with zipfile.ZipFile(output) as archive:
        names = set(archive.namelist())
        required = {
            f"{PACKAGE_FOLDER}/Arduino IDE.exe",
            f"{PACKAGE_FOLDER}/Start-ArduinoIDE.exe",
            f"{PACKAGE_FOLDER}/ArduinoIDE-Portable-README.txt",
            f"{PACKAGE_FOLDER}/ArduinoIDE-LICENSE.txt",
            f"{PACKAGE_FOLDER}/data/arduino-cli-path.txt",
            f"{PACKAGE_FOLDER}/data/Arduino15/package_index.json",
            f"{PACKAGE_FOLDER}/data/Arduino15/library_index.json",
        }
        for tool in REQUIRED_BUILTIN_TOOLS:
            prefix = (
                f"{PACKAGE_FOLDER}/data/Arduino15/packages/builtin/tools/{tool}/"
            )
            if not any(
                name.startswith(prefix) and name.casefold().endswith(f"/{tool}.exe".casefold())
                for name in names
            ):
                raise ValueError(f"Offline archive is missing builtin:{tool} Windows executable")
        bootstrap_entries = [
            name for name in names if name.endswith("/portable-bootstrap.js")
        ]
        if len(bootstrap_entries) != 1:
            raise ValueError(f"Offline archive must contain one portable bootstrap: {bootstrap_entries}")
        missing = required - names
        if missing:
            raise ValueError(f"Offline archive is missing: {sorted(missing)}")
        forbidden = [name for name in names if name.endswith(
            ("Install-ArduinoIDE.ps1", "Download-ArduinoIDE.ps1", "ArduinoIDEPortable.nsi")
        )]
        if forbidden:
            raise ValueError(f"Online installer files leaked into offline archive: {forbidden}")
        bad_file = archive.testzip()
        if bad_file:
            raise ValueError(f"CRC check failed for {bad_file}")
    print(f"Offline archive: {output}")
    print(f"Size: {output.stat().st_size} bytes")
    print(f"SHA-256: {sha256(output)}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--launcher", required=True, type=Path)
    parser.add_argument("--readme", required=True, type=Path)
    parser.add_argument("--license", required=True, type=Path)
    parser.add_argument("--bootstrap", type=Path,
                        default=Path(__file__).with_name("portable-bootstrap.js"))
    parser.add_argument("--runtime-data", required=True, type=Path,
                        help="Prepared Arduino15 directory containing official indexes and builtin tools")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--expected-sha256", default=OFFICIAL_SHA256)
    parser.add_argument("--expected-size", type=int, default=OFFICIAL_SIZE)
    args = parser.parse_args()
    build_archive(
        args.archive, args.launcher, args.readme, args.license, args.output,
        args.expected_sha256, args.expected_size, args.bootstrap, args.runtime_data,
    )


if __name__ == "__main__":
    main()
