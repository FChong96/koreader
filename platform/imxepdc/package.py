#!/usr/bin/env python3
"""Assemble the i.MX EPDC distribution using KOReader's native AArch64 evdev runtime."""
import argparse
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile

platform = Path(__file__).resolve().parent
root = platform.parent.parent


def git(*args):
    return subprocess.check_output(["git", *args], cwd=root, text=True).strip()


def copy(src, dst):
    if src.is_dir():
        shutil.copytree(src, dst, ignore=shutil.ignore_patterns(".git", "__pycache__"))
    else:
        shutil.copy2(src, dst)


def check_arm64(path):
    with path.open("rb") as binary:
        header = binary.read(20)
    if header[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", header, 18)[0] != 183:
        raise ValueError(f"{path} must be a little-endian AArch64 ELF")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path, help="unpacked native KOReader directory")
    parser.add_argument("library", type=Path, help="libimxepdc.so built for the target")
    parser.add_argument("output", type=Path, help="output .tar.gz")
    args = parser.parse_args()
    revision = (args.runtime / "git-rev").read_text().strip()
    if not revision.endswith("_remarkable-aarch64"):
        parser.error("use KOReader's remarkable-aarch64 native evdev runtime")
    version = revision.split("_")[0]
    match = re.search(r"-g([0-9a-f]+)$", version)
    rev = match[1] if match else version
    for dependency in ("base", "l10n", "resources/fonts"):
        if git("rev-parse", f"{rev}:{dependency}") != git("rev-parse", f"HEAD:{dependency}"):
            parser.error(f"{dependency} differs from the runtime; build a matching native runtime")
    check_arm64(args.runtime / "luajit")
    check_arm64(args.library)
    if args.output.exists():
        parser.error(f"{args.output} already exists")
    with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        tree = Path(work) / "koreader"
        tree.mkdir()
        for name in ("common", "data", "ffi", "fonts", "jit", "l10n", "libs", "luajit", "sdcv"):
            copy(args.runtime / name, tree / name)
        for name in ("frontend", "plugins", "reader.lua", "setupkoenv.lua", "datastorage.lua",
                     "defaults.lua", "README.md", "COPYING"):
            copy(root / name, tree / name)
        shutil.copytree(root / "resources", tree / "resources", ignore=shutil.ignore_patterns("fonts", ".git"))
        copy(args.library, tree / "libs/libimxepdc.so")
        copy(platform / "koreader.sh", tree / "koreader.sh")
        copy(platform / "README.md", tree / "README_imxepdc.md")
        for name in ("ota", "screenshots"):
            (tree / name).mkdir()
        # Upstream may ship a nightly one frontend commit behind this checkout.
        description = git("describe", "--tags", "--match", "v[0-9]*", "--always")
        if not description.startswith("v"):
            description = version.split("-")[0] + "-0-g" + git("rev-parse", "--short", "HEAD")
        (tree / "git-rev").write_text(description + "_imxepdc\n")
        tmp = Path(work) / "package.tar.gz"
        with tarfile.open(tmp, "w:gz", compresslevel=3, dereference=True) as archive:
            archive.add(tree, arcname="koreader")
        os.link(tmp, args.output)


if __name__ == "__main__":
    main()
