# OpenMC Project Studio

[简体中文](README.zh-CN.md) · [Downloads](https://github.com/githubofWangLei/OpenMC-Project-Studio/releases/latest) · [English user guide](docs/manual/User-Guide.en.md) · [中文使用手册](docs/manual/User-Guide.zh-CN.md)

OpenMC Project Studio is a bilingual Qt desktop application for building, running and reviewing OpenMC transport models. It connects a native Open CASCADE geometry workspace to the OpenMC installation that you select. A Studio project (`.omcp`) brings geometry, materials, sources, tallies and run settings together. You can also export a runnable OpenMC project and inspect its input files.

## Where to start

1. Download the archive for your operating system from Releases. Extract the complete archive. On Windows, open the versioned Studio executable in `bin`. On Linux, use the launch command in the archive. On macOS, open the application bundle. The results viewer can also be opened separately.
2. Select **语言 / Language** to choose English or Simplified Chinese. Open `examples/water-sphere.omcp` from the source distribution or a supplied example directory.
3. In the Project page, choose the Python interpreter and executable from the same OpenMC installation, set the cross-section index and choose a writable output directory. Select your WSL distribution if using WSL on Windows. For activation and depletion, also supply a suitable depletion chain.
4. Follow the guide for the calculation you want. The water sphere includes a fixed source, cell and mesh scores, a detector volume, and a short irradiation/cooling schedule. Its small particle count is intended for learning the controls.

| Task | What Studio provides |
| --- | --- |
| Geometry and materials | STEP assembly import, hierarchy and material coloring, native picking and editing, interference and conversion checks, material assignment, CSG reconstruction, and geometry export to OpenMC XML/Python or DAGMC H5M with the corresponding external converter. |
| Transport | Fixed-source and eigenvalue settings, neutron and photon sources, source libraries and direction previews, cell/mesh and other OpenMC tally filters, run checks, progress, and logs. |
| Activation and shutdown dose | Irradiation schedules with source rates, relative strengths and selected output steps. Independent activation and cell, mesh or instance R2S can use named or custom neutron groups. D1S provides time-corrected responses from coupled transport. Weight windows can be configured for the relevant transport stage. |
| Depletion and data | Coupled transport–depletion, power or source normalization where supported by the chosen solver, inventory and chain inspection, volume estimation and nuclear-data tools. |
| Results | A stand-alone viewer for OpenMC output, mesh rotation, slices and thresholds, linear or logarithmic coloring, tally statistics, time-point selection, normalization, CSV and VTK export for compatible results. |

## Manuals

| Language | Read online | Download or print |
| --- | --- | --- |
| English | [Markdown](docs/manual/User-Guide.en.md) | [PDF](docs/manual/User-Guide.en.pdf) |
| 简体中文 | [Markdown](docs/manual/User-Guide.zh-CN.md) | [PDF](docs/manual/User-Guide.zh-CN.pdf) |

## Repository layout

| Path | Contents |
| --- | --- |
| `src/`, `scripts/`, `data/` | C++/Qt application, OpenMC Python drivers, catalogs and icons |
| `third_party/` | Bundled source components, attribution and provenance |
| [`examples/`](examples/README.md) | Nine worked Studio projects for transport, shutdown dose, variance reduction, inventory and geometry checks, plus the water sphere and STEP assembly |
| `docs/manual/` | User guides in English and Simplified Chinese |
| `packaging/`, `.github/workflows/`, `tests/` | Build and distribution tooling and public smoke tests |
| [GitHub Releases](https://github.com/githubofWangLei/OpenMC-Project-Studio/releases) | Platform archives, source snapshot, manuals and SHA-256 checksums |

See [build instructions](BUILDING.md) to build the application or reproduce the release checks. OpenMC, nuclear cross sections, depletion chains and optional CAD Python environments are configured on the user's machine. [OpenMC documentation](https://docs.openmc.org/en/stable/usersguide/index.html)

## License and contact

The original Studio code is **source available**. You can study it, modify it and redistribute it under the project terms. Developing or distributing a commercial software product or paid software service from this code requires prior written permission. The terms distinguish use of the application to produce calculation results from commercializing the software. Qt, OCCT and other third-party components carry their own licenses. [Project license](LICENSE) · [Third-party notices](THIRD-PARTY.md)

Developed by the OpenMC Project Studio development team (Wang Lei and his Codex). For a problem report, include the application version, operating system, reproduction steps and relevant log lines. Remove private paths or model details before posting a public issue. [Issue tracker](https://github.com/githubofWangLei/OpenMC-Project-Studio/issues) · [Email the team](mailto:1689480109@qq.com)
