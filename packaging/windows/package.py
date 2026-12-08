"""Assemble a relocatable Windows x64 distribution from a release build and its SDKs."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def copy_tree(source, dest):
    shutil.copytree(source, dest, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("__pycache__", "*.pyc", ".git"))


def dependencies(bin_dir, sdk_dirs, objdump):
    candidates = {f.name.lower(): f for directory in sdk_dirs for f in directory.glob("*.dll")}
    system = Path(os.environ["SystemRoot"]) / "System32"
    pending = [*bin_dir.rglob("*.exe"), *bin_dir.rglob("*.dll")]
    checked = set()
    while pending:
        binary = pending.pop()
        if binary in checked:
            continue
        checked.add(binary)
        raw = subprocess.check_output([objdump, "-p", binary], encoding="utf-8", errors="replace")
        for name in re.findall(r"DLL Name:\s*([^\s]+)", raw, flags=re.I):
            dest = bin_dir / name
            if dest.is_file():
                continue
            source = candidates.get(name.lower())
            if source:
                shutil.copy2(source, dest)
                pending.append(dest)
            elif not (system / name).exists() and not name.lower().startswith(("api-ms-", "ext-ms-")):
                raise RuntimeError(f"{binary.name} requires missing DLL {name}")


def package(args):
    app = next(args.build.glob("OpenMCProjectStudio-v" + args.version + ".exe"))
    label = f"OpenMCProjectStudio-v{args.version}-windows-x86_64"
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output) as temp:
        root = Path(temp) / label
        binaries = root / "bin"
        binaries.mkdir(parents=True)
        for executable in [app, *(args.build / (name + ".exe") for name in
                            ("OpenMCResultsViewer", "OpenMCGeometryWorker", "OpenMCRunPreparation"))]:
            shutil.copy2(executable, binaries)
        for group, plugins in {"platforms": ["qwindows", "qoffscreen"], "imageformats": ["qjpeg", "qico", "qgif"],
                               "tls": ["qschannelbackend"]}.items():
            (binaries / group).mkdir()
            for plugin in plugins:
                shutil.copy2(args.qt / "plugins" / group / (plugin + ".dll"), binaries / group)
        (binaries / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\n", encoding="ascii")
        dependencies(binaries, [args.qt / "bin", args.mingw / "bin", args.occt / "win64/gcc/bin"],
                     args.mingw / "bin/objdump.exe")
        copy_tree(args.occt / "src", root / "share/opencascade/resources")
        simple = ROOT / "third_party/SimpleCAD"
        copy_tree(simple / "simplecad", root / "third_party/SimpleCAD/simplecad")
        shutil.copy2(simple / "LICENSE", root / "third_party/SimpleCAD")
        (root / "examples").mkdir()
        for name in ["water-sphere.omcp", "heat-exchanger.step"]:
            shutil.copy2(ROOT / "examples" / name, root / "examples")
        for language in ["zh-CN", "en"]:
            manual = ROOT / "docs/manual" / f"User-Guide.{language}.pdf"
            (root / "docs/manual").mkdir(parents=True, exist_ok=True)
            shutil.copy2(manual, root / "docs/manual")
        shutil.copy2(ROOT / "LICENSE", root)
        notices = ROOT / "THIRD-PARTY.md"
        if not notices.exists():
            notices = ROOT / "packaging/public/THIRD-PARTY.md"
        shutil.copy2(notices, root)
        licenses = root / "licenses"
        copy_tree(args.qt / "LICENSES", licenses / "Qt")
        copy_tree(args.qt / "sbom", licenses / "Qt/sbom")
        copy_tree(ROOT / "packaging/windows/notices", licenses / "Qt/embedded")
        for name in ["LICENSE_LGPL_21.txt", "OCCT_LGPL_EXCEPTION.txt"]:
            shutil.copy2(args.occt / name, licenses)
        for name in ["gcc", "mingw-w64", "winpthreads"]:
            copy_tree(args.mingw / "licenses" / name, licenses / "MinGW" / name)
        for wheel in (ROOT / "scripts/plasma_deps").glob("*.whl"):
            with zipfile.ZipFile(wheel) as archive:
                for item in archive.namelist():
                    if "license" in Path(item).name.lower() and not item.endswith("/"):
                        dest = licenses / wheel.name.split("-")[0] / Path(item).name
                        dest.parent.mkdir(exist_ok=True)
                        dest.write_bytes(archive.read(item))
        shutil.copy2(ROOT / "packaging/windows/START.txt", root)
        archive = Path(temp) / (label + ".zip")
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as output:
            for entry in sorted(root.rglob("*")):
                if entry.is_file():
                    output.write(entry, entry.relative_to(root.parent))
        with zipfile.ZipFile(archive) as output:
            if output.testzip():
                raise RuntimeError("ZIP verification failed")
        target = args.output / archive.name
        os.replace(archive, target)
        print(f"{target}  SHA256={hashlib.sha256(target.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ["build", "qt", "mingw", "occt", "output"]:
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--version", required=True)
    package(parser.parse_args())
