"""Relocate the native Qt/OCCT binaries from a conda-forge SDK and test the delivered archive."""
import argparse
from collections import deque
import hashlib
import json
import os
from pathlib import Path
import platform
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile


def output(*args):
    return subprocess.check_output([str(a) for a in args], text=True)


def copy(source, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, dest)
    dest.chmod(dest.stat().st_mode | 0o200)


class Distribution:
    def __init__(self, root, prefix, mac):
        self.mac = mac
        self.prefix = prefix
        self.app = root
        self.base = root / "Contents" if mac else root
        self.bin = self.base / ("MacOS" if mac else "bin")
        self.lib = self.base / ("Frameworks" if mac else "lib")
        self.plugins = self.base / ("PlugIns" if mac else "plugins")
        self.data = self.base / "Resources" if mac else self.base
        self.pending = deque()
        self.origins = {}
        self.frameworks = set()
        self.system = set()
        self.members = set()

    def enqueue(self, source, dest):
        source = source.resolve(strict=True)
        if dest in self.origins:
            if self.origins[dest] != source:
                raise ValueError(f"Conflicting runtime files for {dest}")
            return
        self.origins[dest] = source
        copy(source, dest)
        self.pending.append((source, dest))
        if self.prefix in source.parents:
            self.members.add(source.relative_to(self.prefix).as_posix())

    def mac_library(self, name, origin):
        if name.startswith(("/System/Library/", "/usr/lib/")):
            self.system.add(name)
            return None
        if name.startswith("@loader_path/"):
            path = origin.parent / name.removeprefix("@loader_path/")
        elif name.startswith("@rpath/"):
            tail = name.removeprefix("@rpath/")
            candidates = [self.prefix / d / tail for d in ("lib", "lib/qt6/lib", "Frameworks")]
            path = next((p for p in candidates if p.is_file()), None)
            if path is None:
                raise FileNotFoundError(f"{name} from {origin}")
        elif name.startswith("@executable_path/"):
            path = self.prefix / "bin" / name.removeprefix("@executable_path/")
        else:
            path = Path(name)
        path = path.resolve(strict=True)
        if self.prefix not in path.parents:
            raise ValueError(f"Unexpected non-system dependency {path} from {origin}")
        frame = next((p for p in path.parents if p.suffix == ".framework"), None)
        if frame is None:
            return path, self.lib / path.name
        target = self.lib / frame.name
        if target not in self.frameworks:
            self.frameworks.add(target)
            shutil.copytree(frame, target, symlinks=True, ignore=shutil.ignore_patterns(
                "Headers", "Modules", "_CodeSignature", "*.prl", "*.la", "*.dSYM"))
        return path, target / path.relative_to(frame)

    def relocate_macos(self, origin, dest):
        ids = output("otool", "-D", origin).splitlines()[1:]
        deps = [line.strip().split(" (compatibility version")[0]
                for line in output("otool", "-L", origin).splitlines()[1:]]
        args = []
        for name in deps:
            if name in ids:
                continue
            library = self.mac_library(name, origin)
            if library:
                src, dst = library
                self.enqueue(src, dst)
                args.extend(["-change", name, "@loader_path/" + os.path.relpath(dst, dest.parent)])
        if ids and self.lib in dest.parents:
            args.extend(["-id", "@rpath/" + dest.relative_to(self.lib).as_posix()])
        # Conda injects build-prefix runpaths. Each load edge now names its relocated library.
        for rpath in re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.+?) \(offset", output("otool", "-l", origin)):
            if rpath.startswith("/"):
                args.extend(["-delete_rpath", rpath])
        if args:
            subprocess.run(["install_name_tool", *args, dest], check=True)

    def relocate_linux(self, origin, dest):
        # These interfaces belong to the host's C library and graphics driver.
        host = re.compile(r"(?:ld-linux[^/]*|lib(?:c|m|pthread|dl|rt|resolv|util|anl|GL|GLX|OpenGL|GLdispatch|EGL|GLESv2|drm))\.so(?:\..*)?$")
        for name in re.findall(r"\(NEEDED\).*?\[(.*?)\]", output("readelf", "-d", origin)):
            if host.fullmatch(name):
                self.system.add(name)
                continue
            lib = self.prefix / "lib" / name
            if not lib.is_file():
                raise FileNotFoundError(f"Dependency {name} of {origin} missing in {self.prefix}")
            self.enqueue(lib, self.lib / name)
        rel = os.path.relpath(self.lib, dest.parent)
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN" if rel == "." else "$ORIGIN/" + rel, dest], check=True)

    def deploy(self):
        while self.pending:
            origin, dest = self.pending.popleft()
            if self.mac:
                self.relocate_macos(origin, dest)
            else:
                self.relocate_linux(origin, dest)

    def notices(self):
        unused = self.members.copy()
        records = []
        for record in sorted((self.prefix / "conda-meta").glob("*.json")):
            pkg = json.loads(record.read_text())
            matched = set(pkg.get("files", [])) & self.members
            if not matched:
                continue
            unused.difference_update(matched)
            cached = Path(pkg.get("extracted_package_dir") or pkg.get("link", {}).get("source", ""))
            license_dir = cached / "info" / "licenses"
            target = self.data / "licenses" / record.stem
            if not license_dir.is_dir() and pkg["name"] == "libfreetype6":
                # FreeType supplies license texts in the main output of its split recipe.
                license_dir = next(cached.parent.glob(f"freetype-{pkg['version']}-*/info/licenses"), license_dir)
            if license_dir.is_dir():
                shutil.copytree(license_dir, target)
            else:
                for item in pkg["files"]:
                    if item.startswith("share/licenses/") and (self.prefix / item).is_file():
                        copy(self.prefix / item, target / Path(item).relative_to("share/licenses"))
                if not target.is_dir():
                    raise FileNotFoundError(f"License texts missing for {record.stem} in {cached}")
            if pkg["name"] in ("libgcc","libstdcxx") and Path("/usr/share/common-licenses/GPL-3").is_file():
                copy(Path("/usr/share/common-licenses/GPL-3"), target / "GPL-3.txt")
            if pkg["name"] == "occt":
                copy(self.prefix / "share/doc/opencascade/OCCT_LGPL_EXCEPTION.txt", target / "OCCT_LGPL_EXCEPTION.txt")
            records.append({k: pkg.get(k) for k in ("name", "version", "build", "license", "url", "sha256")})
        if unused:
            raise RuntimeError(f"Files without a conda package owner: {sorted(unused)}")
        (self.data / "licenses" / "runtime.json").write_text(json.dumps(
            {"packages": records, "host_system_libraries": sorted(self.system)}, indent=2) + "\n")


def add_resources(pkg, source):
    resources = pkg.prefix / "share" / "opencascade" / "resources"
    shutil.copytree(resources, pkg.data / "share/opencascade/resources")
    pkg.members.update(p.relative_to(pkg.prefix).as_posix() for p in resources.rglob("*") if p.is_file())
    simplecad = source / "third_party" / "SimpleCAD"
    if (simplecad / "simplecad").is_dir():
        dst = pkg.data / "third_party" / "SimpleCAD"
        shutil.copytree(simplecad / "simplecad", dst / "simplecad", ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
        copy(simplecad / "LICENSE", dst / "LICENSE")
    for name in ("LICENSE", "THIRD-PARTY.md", "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_NOTICES.txt"):
        if (source / name).is_file():
            copy(source / name, pkg.data / name)
    for name in ("third_party/licenses", "licenses"):
        directory = source / name
        if directory.is_dir():
            shutil.copytree(directory, pkg.data / "licenses" / "project", dirs_exist_ok=True)
    public_notices = source / "packaging/public/THIRD-PARTY.md"
    if public_notices.is_file() and not (pkg.data / "THIRD-PARTY.md").exists():
        copy(public_notices,pkg.data / "THIRD-PARTY.md")
    for name in ("water-sphere.omcp", "heat-exchanger.step"):
        copy(source / "examples" / name, pkg.data / "examples" / name)
    for language in ("en", "zh-CN"):
        manual = Path("docs/manual") / f"User-Guide.{language}.pdf"
        copy(source / manual, pkg.data / manual)
    for wheel in (source / "scripts/plasma_deps").glob("*.whl"):
        with zipfile.ZipFile(wheel) as archive:
            for entry in archive.namelist():
                if "license" in Path(entry).name.lower() and not entry.endswith("/"):
                    target = pkg.data / "licenses" / wheel.name.split("-")[0] / Path(entry).name
                    target.parent.mkdir(parents=True,exist_ok=True)
                    target.write_bytes(archive.read(entry))
    for parent in (pkg.prefix / "share/qt6", pkg.prefix / "lib/qt6", pkg.prefix):
        path = parent / "translations/qtbase_zh_CN.qm"
        if path.exists():
            copy(path, pkg.data / "translations" / path.name)
            pkg.members.add(path.relative_to(pkg.prefix).as_posix())
            break
    conf = pkg.data / "qt.conf" if pkg.mac else pkg.bin / "qt.conf"
    conf.write_text("[Paths]\nPrefix=.\nPlugins=PlugIns\nTranslations=Resources/translations\n" if pkg.mac
                    else "[Paths]\nPrefix=..\nPlugins=plugins\nTranslations=translations\n")


def smoke(pkg, main):
    with tempfile.TemporaryDirectory() as working:
        env = {k:v for k,v in os.environ.items() if not k.startswith(("CONDA", "MAMBA", "CSF_", "QT_", "DYLD_", "LD_"))}
        env.update(PATH="/usr/bin:/bin:/usr/sbin:/sbin", OPENMC_STUDIO_SETTINGS_DIR=working,
                   XDG_CONFIG_HOME=working, OPENMC_STUDIO_LANGUAGE="en")
        if not pkg.mac:
            env["QT_QPA_PLATFORM"] = "xcb"
        def run(program, *args, stdin=None):
            result = subprocess.run([str(pkg.bin / program), *args], env=env, cwd=working, timeout=90,
                                    input=stdin, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
            if result.returncode:
                raise RuntimeError(f"{program} {args}: exit {result.returncode}\n{result.stdout[-4000:]}")
            print(f"{program} {' '.join(map(str,args))}: exit {result.returncode}", flush=True)
        for lang in ("zh_CN","en"):
            env["OPENMC_STUDIO_LANGUAGE"] = lang
            run(main, "--smoke-test-viewport")
            run("OpenMCResultsViewer", "--smoke-test")
        request = Path(working) / "request.json"
        report = Path(working) / "report.json"
        request.write_text(json.dumps({"path":str(pkg.data / "examples/heat-exchanger.step"),"nonce":"release-test"}))
        run("OpenMCGeometryWorker", str(request), str(report))
        value = json.loads(report.read_text())
        if not (value.get("ok") and value.get("nonce") == "release-test" and len(value.get("bodies",[])) >= 9):
            raise RuntimeError(f"Invalid STEP import: {value.get('error', 'missing bodies or nonce')}")
        project = json.loads((pkg.data / "examples/water-sphere.omcp").read_text(encoding="utf-8"))
        project["backend"] = "Native"
        prepared = Path(working) / "prepared"
        run("OpenMCRunPreparation", str(prepared), stdin=json.dumps({"config":project,"standalone":True,"task":"export"}))
        if not (prepared / "model.py").is_file() or json.loads((prepared / "project.json").read_text()) != project:
            raise RuntimeError("Preparation worker did not preserve the sample project")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ("prefix","source","build","output"):
        ap.add_argument("--"+name, type=Path, required=True)
    args = ap.parse_args()
    system = platform.system()
    mac = system == "Darwin"
    tag = {"Linux":"linux", "Darwin":"macos"}[system] + "-" + platform.machine()
    version = re.search(r"^CMAKE_PROJECT_VERSION:STATIC=(.+)$", (args.build / "CMakeCache.txt").read_text(), re.M)[1].strip()
    name = f"OpenMCProjectStudio-v{version}"
    stem = f"{name}-{tag}"
    dest = args.output.resolve() / tag
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="studio-dist-") as temp:
        temp = Path(temp)
        pkg = Distribution(temp / ("OpenMC Project Studio.app" if mac else stem), args.prefix.resolve(), mac)
        for exe in (name,"OpenMCResultsViewer","OpenMCGeometryWorker","OpenMCRunPreparation"):
            pkg.enqueue(args.build / exe, pkg.bin / exe)
        plugins = next(p for p in (pkg.prefix/"lib/qt6/plugins",pkg.prefix/"plugins") if p.is_dir())
        suffix = ".dylib" if mac else ".so"
        groups = {"platforms":["qcocoa" if mac else "qxcb","qoffscreen"],
                  "imageformats":["qjpeg","qsvg","qico","qtiff","qwebp"],"iconengines":["qsvgicon"]}
        if not mac:
            groups["xcbglintegrations"] = ["qxcb-glx-integration"]
        for group, names in groups.items():
            for plugin in names:
                filename = "lib" + plugin + suffix
                pkg.enqueue(plugins / group / filename, pkg.plugins / group / filename)
        pkg.deploy()
        add_resources(pkg, args.source)
        pkg.notices()
        if mac:
            with (pkg.base / "Info.plist").open("wb") as f:
                plistlib.dump({"CFBundlePackageType":"APPL","CFBundleIdentifier":"org.openmcstudio.projectstudio",
                               "CFBundleName":"OpenMC Project Studio","CFBundleExecutable":name,
                               "CFBundleShortVersionString":version,"CFBundleVersion":version,
                               "NSHighResolutionCapable":True}, f)
            for binary in pkg.origins:
                subprocess.run(["codesign","--force","--sign","-","--timestamp=none",binary],check=True)
            for framework in pkg.frameworks:
                subprocess.run(["codesign","--force","--sign","-","--timestamp=none",framework],check=True)
            subprocess.run(["codesign","--force","--sign","-","--timestamp=none",pkg.app],check=True)
            subprocess.run(["codesign","--verify","--deep","--strict",pkg.app],check=True)
            archive = temp / (stem + ".zip")
            subprocess.run(["ditto","-c","-k","--sequesterRsrc","--keepParent",pkg.app,archive],check=True)
        else:
            launcher = pkg.app / "OpenMCProjectStudio"
            launcher.write_text('#!/bin/sh\nexec "$(dirname "$0")/bin/' + name + '" "$@"\n')
            launcher.chmod(0o755)
            archive = temp / (stem + ".tar.gz")
            with tarfile.open(archive,"w:gz",compresslevel=6) as tar:
                tar.add(pkg.app,arcname=pkg.app.name)
        # Test the archive after extraction to a different path, without the build SDK in PATH.
        relocated = temp / "relocation check"
        relocated.mkdir()
        if mac:
            subprocess.run(["ditto","-x","-k",archive,relocated],check=True)
        else:
            with tarfile.open(archive) as tar:
                tar.extractall(relocated,filter="data")
        smoke(Distribution(relocated / pkg.app.name,pkg.prefix,mac), name)
        temp_out = dest / (archive.name + ".partial")
        shutil.copyfile(archive,temp_out)
        temp_out.replace(dest / archive.name)
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        (dest / (archive.name+".sha256")).write_text(f"{digest}  {archive.name}\n")
        print(f"{dest / archive.name}  SHA-256 {digest}")


if __name__ == "__main__":
    main()
