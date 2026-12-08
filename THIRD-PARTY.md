# Third-party components · 第三方组件

The original Studio software uses the [project license](LICENSE). The following components retain their upstream licenses. The release archives carry notices for the dependencies that they distribute. Application-generated calculation files belong to the user under the terms governing their input data.

| Component | How Studio uses it | Upstream and notices |
| --- | --- | --- |
| Qt 6 | Widgets, files, processes, networking and XML. Shared libraries and native platform plugins. | [Qt base source](https://github.com/qt/qtbase), [Qt third-party notices](https://doc.qt.io/qt-6/licenses-used-in-qt.html), [Qt licensing](https://doc.qt.io/qt-6/licensing.html) |
| Open CASCADE Technology | STEP/BRep, exact CAD operations, selection and native graphics. Shared libraries. | [OCCT](https://github.com/Open-Cascade-SAS/OCCT), LGPL-2.1 with the OCCT exception |
| SimpleCAD | Selected modeling operations through its Python API and toolbar icons, including PNG renderings of the upstream SVG artwork. The bundled code is from revision `dabadf33473abd40f341355cf0861082a7121ffb`. | [Upstream source](https://github.com/igsova/SimpleCAD/tree/dabadf33473abd40f341355cf0861082a7121ffb), [MIT license](third_party/SimpleCAD/LICENSE) |
| NeSST 1.1.5 and openmc-plasma-source 0.9.1 | The optional tokamak mesh source uses unmodified upstream wheels. Each contains its upstream notices. | [NeSST](https://pypi.org/project/NeSST/1.1.5/), [openmc-plasma-source](https://pypi.org/project/openmc-plasma-source/0.9.1/) |
| OpenMC | External solver and Python runtime, selected in the Project page. | [OpenMC](https://github.com/openmc-dev/openmc), [license](https://github.com/openmc-dev/openmc/blob/develop/LICENSE) |
| GEOUNED, FreeCAD and cad_to_dagmc | Optional, separately installed CAD converters. Choose their interpreter in the project environment settings. | [GEOUNED](https://github.com/GEOUNED-org/GEOUNED), [FreeCAD](https://github.com/FreeCAD/FreeCAD), [cad_to_dagmc](https://github.com/fusion-energy/cad_to_dagmc) |
| Scientific Python libraries | NumPy, SciPy, VTK, h5py and other optional packages run in the user's configured environment. Requirements vary by operation. | Consult the selected environment's package metadata and the user manual. |

## Windows distribution

The Windows package uses Qt Base 6.8.3, Open CASCADE 7.9.3 and the MinGW-w64 GCC 13.1 runtime. Qt is provided under LGPLv3. Its license, the GPL text and the supplier's software bill of materials are in `licenses/Qt`. OCCT's LGPL-2.1 text and exception and the MinGW runtime notices are under `licenses/`. The upstream releases include the libraries' build scripts and notices for embedded components. [Qt Base 6.8.3 corresponding source](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz) · [OCCT V7_9_3 corresponding source](https://github.com/Open-Cascade-SAS/OCCT/tree/V7_9_3) · [MinGW GCC 13.1 builds](https://github.com/niXman/mingw-builds-binaries/releases/tag/13.1.0-rt_v11-rev1)

To test a modified compatible runtime, make a copy of the extracted package. Close Studio and Viewer, replace the corresponding DLLs in `bin/` and, for Qt plugins, in its plugin subdirectories. Rebuild the application from the supplied CMake sources if the library ABI changes. The original Studio license preserves your right to replace, debug, reverse engineer for debugging modifications, and relink these third-party components under their licenses.

## Linux and macOS

Consult the notices and dependency manifest accompanying the platform build for its exact versions. Retain the notices when redistributing third-party files. Nuclear data and depletion chains have their own provenance and distribution conditions and are selected separately by the user.

## 中文说明

本项目对原创部分的非商业软件条款仅适用于团队有权授权的内容。Qt、Open CASCADE、SimpleCAD、Python 依赖及外部求解器均适用各自的许可。发行包中的动态库允许按相应许可替换和重新链接。Windows 版的第三方许可及 Qt 组件清单位于 `licenses/`。核截面库和燃耗链由用户另行选择。
