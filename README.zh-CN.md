# OpenMC Project Studio

[English](README.md) · [下载发行版](https://github.com/githubofWangLei/OpenMC-Project-Studio/releases/latest) · [中文操作手册](docs/manual/User-Guide.zh-CN.md) · [英文操作手册](docs/manual/User-Guide.en.md)

OpenMC Project Studio 是一款用于中子、光子输运和活化分析的中英双语桌面软件。用户可以在同一窗口查看 STEP 装配、给几何体分配材料、定义粒子源和计分项，再调用选定的 OpenMC 内核运行计算。工程文件采用 `.omcp` 格式，也可以导出完整的 OpenMC 输入工程。

## 第一次使用

1. 从发行页下载相应平台的压缩包并完整解压。Windows 打开 `bin` 中带版本号的 Studio 程序，Linux 使用包内启动入口，macOS 打开应用程序包。计算结果查看器也可以独立启动。
2. 在 **语言 / Language** 中选择简体中文或 English。从“文件”菜单打开源码或发行包示例目录中的 `examples/water-sphere.omcp`。
3. 在“工程”页选择同一套 OpenMC 环境中的 Python 和可执行文件，设置截面库索引与可写的输出目录。Windows 使用 WSL 时还要选择发行版。活化、停堆和燃耗工作流需要相应的燃耗链。
4. 按手册选择计算流程。水球示例包含定源、栅元与网格计分、探测体积及辐照/冷却历程，粒子数适合熟悉界面。

## 软件特色

| 功能 | 可完成的操作 |
| --- | --- |
| CAD 与材料 | 导入 STEP 装配，切换层级与材料着色，选取和编辑体、面、边，分配材料，检查几何干涉与转换问题。搭配外部转换器可导出 OpenMC XML、Python 或 DAGMC H5M。 |
| 输运计算 | 配置固定源或本征值计算，设置中子与光子源、粒子数和批次，查看源的位置与方向，定义栅元/网格及其他筛选器的 Tally，查看预检结果、进度与日志。 |
| 活化与停堆 | 在表格中设置辐照、冷却和步末输出。独立活化与 R2S 可选标准或自定义中子群结构。支持栅元、网格和实例 R2S，以及通过耦合输运和时间修正计算响应的 D1S。可按流程配置权窗。 |
| 燃耗与数据工具 | 配置耦合输运–燃耗、归一化与步长，查看库存，检查燃耗链，估算体积并核查核数据库。 |
| 后处理 | 独立查看 OpenMC 输出文件，旋转三维网格，按范围筛选或切片，切换线性/对数色标，查看统计误差与指定时刻结果，并导出 CSV 或兼容的 VTK 文件。 |

## 说明书

| 语言 | 在线阅读 | 下载与打印 |
| --- | --- | --- |
| 简体中文 | [Markdown](docs/manual/User-Guide.zh-CN.md) | [PDF](docs/manual/User-Guide.zh-CN.pdf) |
| English | [Markdown](docs/manual/User-Guide.en.md) | [PDF](docs/manual/User-Guide.en.pdf) |

## 文件位置

| 位置 | 内容 |
| --- | --- |
| `src/`、`scripts/`、`data/` | C++/Qt 界面、OpenMC 计算驱动、数据目录和图标 |
| `third_party/` | 随附的第三方组件及来源说明 |
| [`examples/`](examples/README.md) | 九个经本机验证的蒙卡例题，附中英文操作步骤和结果；另有水球入门工程与换热器 STEP 装配 |
| `docs/manual/` | 中英文操作手册 |
| `packaging/`、`.github/workflows/`、`tests/` | 构建和发行工具、公开测试 |
| [GitHub Releases](https://github.com/githubofWangLei/OpenMC-Project-Studio/releases) | 分平台程序包、源码归档、手册和 SHA-256 校验值 |

自行编译可参阅构建说明。OpenMC、核截面库、燃耗链及可选 CAD Python 环境由使用者配置。[构建说明](BUILDING.md) · [OpenMC 官方用户指南](https://docs.openmc.org/en/stable/usersguide/index.html)

## 使用许可与联系

本项目原创部分采用**源码公开、限制商业软件开发**的许可。允许按许可学习、修改和分享。使用源码或其实质部分开发商业软件、收费服务或将其集成到商业产品，需取得书面授权。用户使用软件生成的计算结果与软件开发授权分别约定。第三方组件适用各自的许可。[项目许可](LICENSE) · [第三方声明](THIRD-PARTY.md)

开发者为 OpenMC Project Studio 开发团队（王磊和他的 Codex）。反馈问题时请注明版本、操作系统、复现步骤并附上相关日志。在公开问题中请先移除私人路径和模型信息。[提交问题](https://github.com/githubofWangLei/OpenMC-Project-Studio/issues) · [联系开发团队](mailto:1689480109@qq.com)
