#!/usr/bin/env python3
"""Build a per-user NSIS installer from a verified Windows portable bundle."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def bundle_files(bundle: Path) -> list[Path]:
    required = (
        "mdgui.exe",
        "mmdr.exe",
        "plugins/platforms/qwindows.dll",
        "licenses/mmdr-LICENSE.txt",
        "README.txt",
        "PE-IMPORTS.txt",
        "VERSION",
    )
    for name in required:
        if not (bundle / name).is_file():
            raise ValueError(f"Bundle is missing {name}")

    expected = set()
    for line in (bundle / "SHA256SUMS").read_text(encoding="utf-8").splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  ([A-Za-z0-9._+/-]+)", line)
        if not match:
            raise ValueError(f"Invalid SHA256SUMS line: {line!r}")
        relative = Path(match.group(2))
        if relative.is_absolute() or ".." in relative.parts or relative in expected:
            raise ValueError(f"Unsafe or duplicate bundle path: {relative}")
        file = bundle / relative
        if not file.is_file() or file.is_symlink():
            raise ValueError(f"Missing or unsafe bundle file: {relative}")
        digest = hashlib.sha256(file.read_bytes()).hexdigest()
        if digest != match.group(1):
            raise ValueError(f"Checksum mismatch: {relative}")
        expected.add(relative)

    actual = {path.relative_to(bundle) for path in bundle.rglob("*") if path.is_file()}
    if actual != expected | {Path("SHA256SUMS")}:
        raise ValueError("Bundle contents differ from SHA256SUMS")
    return sorted(actual)


def bundle_version(bundle: Path, requested=None) -> str:
    version = (bundle / "VERSION").read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", version):
        raise ValueError("Bundle VERSION must contain MAJOR.MINOR.PATCH")
    if any(int(part) > 65535 for part in version.split(".")):
        raise ValueError("Version components must fit Windows version resources")
    if requested is not None and requested != version:
        raise ValueError("Requested installer version differs from bundle VERSION")
    return version


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--makensis", default="makensis")
    parser.add_argument("--nsis-dir", type=Path)
    parser.add_argument("--version", help="Optional version check; must match bundle VERSION")
    args = parser.parse_args()

    bundle = args.bundle.resolve(strict=True)
    output = args.output.resolve()
    if output.is_relative_to(bundle):
        raise ValueError("Installer output must be outside the portable bundle")
    if output.exists():
        raise ValueError(f"Installer already exists: {output}")
    files = bundle_files(bundle)
    version = bundle_version(bundle, args.version)
    output.parent.mkdir(parents=True, exist_ok=True)
    project = Path(__file__).resolve().parent.parent

    directories = {parent for path in files for parent in path.parents if parent != Path(".")}
    with TemporaryDirectory(prefix="mdgui-nsis-", dir=output.parent) as temp:
        manifest = Path(temp) / "UninstallFiles.nsh"
        lines = []
        for path in files:
            relative = path.as_posix().replace("/", "\\")
            lines.append(f'Delete "$INSTDIR\\{relative}"')
        for path in sorted(directories, key=lambda item: (-len(item.parts), str(item))):
            relative = path.as_posix().replace("/", "\\")
            lines.append(f'RMDir "$INSTDIR\\{relative}"')
        manifest.write_text("\n".join(lines) + "\n", encoding="utf-8")

        command = [
            args.makensis,
            f"-DBUNDLE_DIR={bundle}",
            f"-DOUTPUT_FILE={output}",
            f"-DICON_FILE={project / 'assets/windows/mdgui.ico'}",
            f"-DUNINSTALL_INCLUDE={manifest}",
            f"-DAPP_VERSION={version}",
            f"-DAPP_SIZE_KB={sum((bundle / path).stat().st_size for path in files) // 1024}",
            str(project / "packaging/windows/MDGUI.nsi"),
        ]
        environment = os.environ.copy()
        if args.nsis_dir:
            environment["NSISDIR"] = str(args.nsis_dir.resolve(strict=True))
        result = subprocess.run(command, capture_output=True, text=True, env=environment)
        log = output.with_suffix(".build.log")
        log.write_text(result.stdout + result.stderr, encoding="utf-8")
        if result.returncode != 0:
            print("\n".join((result.stdout + result.stderr).splitlines()[-30:]), file=sys.stderr)
            return result.returncode

    if not output.is_file():
        raise ValueError(f"NSIS did not create {output}")
    print(f"Installer: {output} ({output.stat().st_size} bytes)")
    print(f"Bundle files: {len(files)}; log: {log}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        raise SystemExit(1) from error
