# Building and reproducing a distribution

Studio, the results viewer, the geometry worker and the run-preparation worker are separate executables. Use the same architecture and compatible compiler ABI for Qt, OCCT and Studio. The launchable application and its runtime libraries travel together. An OpenMC Python environment and nuclear data are separate runtime dependencies.

## Windows x86-64

The Windows build uses Qt 6.8.3 for MinGW x64, MinGW-w64 GCC 13.1, Open CASCADE 7.9.3 built with that compiler, CMake 3.20 or newer, and Python 3. Install Qt Widgets, Network, Xml, Concurrent and Test. Configure OCCT with its visualization and data exchange modules. The packaging script expects the OCCT installation layout with `cmake/`, `src/Shaders/` and `win64/gcc/bin/`. If Qt's MinGW make tools have problems with your path, clone into a short directory such as `C:\work\studio`.

From the source root in PowerShell, set the SDK prefixes to your installations and run:

```powershell
.\packaging\windows\Build.ps1 -Qt C:\SDK\Qt\6.8.3\mingw_64 -MinGW C:\SDK\Qt\Tools\mingw1310_64 -Occt C:\SDK\occt
```

This builds and tests the public source, gathers the actual DLL dependencies of the four programs and plugins with MinGW objdump, and writes the Windows archive under `release-out/artifacts/windows-x86_64/`. Keep the archive directory structure when extracting it.

## Linux x86-64 and macOS Apple Silicon

The native release workflow creates a conda-forge SDK. Use the same pins as `.github/workflows/unix-release.yml`. The Linux package uses the host graphics stack. For a headless Ubuntu 22.04 workstation, install the virtual X server and Mesa/GLVND runtime packages used by the acceptance tests:

```sh
sudo apt-get install xvfb libgl1 libegl1 libopengl0 libgles2 libgl1-mesa-dri libglx-mesa0 libegl-mesa0 fonts-noto-cjk
```

With the SDK activated, run the command for your platform:

```sh
# Linux, with a virtual X display
STUDIO_BUILD_TESTS=ON xvfb-run -a bash scripts/Build-Unix.sh
# macOS, on an Apple Silicon Mac
STUDIO_BUILD_TESTS=ON bash scripts/Build-Unix.sh
```

The packaging tool relocates the native libraries and plugins and exercises the extracted binaries. See the workflow for the exact SDK, platform-specific packages and smoke check arguments. Overrides include `STUDIO_BUILD_DIR`, `STUDIO_BUILD_JOBS` and `STUDIO_RELEASE_DIR`. A local ad-hoc signature on macOS identifies the bundled binaries; distribution notarization requires an Apple Developer identity.

## Runtime and examples

Use a Python environment in which `import openmc` succeeds and a matching OpenMC executable. Different tasks require different optional interfaces, data and converters. For example, activation needs a compatible depletion chain and transport data for the model, and decay-photon calculations need photon data and decay spectra. The public distribution includes small example inputs. Select databases licensed for your intended use. [OpenMC installation](https://docs.openmc.org/en/stable/quickinstall.html) · [User guide](docs/manual/User-Guide.en.md)

## 中文

Windows 请安装同一 MinGW ABI 的 Qt 与 OCCT，按上方 PowerShell 示例替换三个 SDK 路径。Linux 和 macOS 使用工作流中的 conda-forge 依赖与版本号，再运行本平台的构建命令。程序、运行库、核数据和用户模型分别管理。安装完成后，可在“工程”页选择运行时并打开水球工程试用。[中文操作手册](docs/manual/User-Guide.zh-CN.md)
