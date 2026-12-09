# OpenMC Project Studio 蒙卡例题 · Monte Carlo tutorials

使用 Studio 0.23.0，从 **01 中子输运** 入门，再用 **03 D1S** 和 **04 栅元 R2S** 对照同一水球的三个停机时刻。每一题均含可直接打开的 `.omcp`、中英文操作步骤及一次本机运行的结果。

| 例题 / Tutorial | 要回答的问题 |
| --- | --- |
| [01 中子定源输运 / Neutron transport](01-neutron-transport/) | 怎样从径迹计分得到内球、外壳的平均通量和三维网格通量？ |
| [02 光子输运与能谱 / Photon spectrum](02-photon-spectrum/) | 662 keV 光子在水中散射后落入哪些能群？ |
| [03 D1S 停机剂量 / D1S](03-d1s/) | 怎样从一次耦合输运中读出三个冷却时刻的光子剂量率？ |
| [04 栅元 R2S / Cell R2S](04-cell-r2s/) | 怎样从中子反应率、活化库存走到分时刻衰变源和光子输运？ |
| [05 MAGIC 减方差 / Weight windows](05-magic-weight-windows/) | 怎样生成、加载权窗，并判断它是否提高了指定计分的效率？ |
| [06 独立活化 / Activation](06-cell-activation/) | 关源后怎样查看活度与衰变热？ |
| [07 耦合燃耗 / Coupled depletion](07-coupled-depletion/) | 怎样用固定源率推进材料成分、读取 N16 原子数？ |
| [08 随机体积与切片 / Volume and slice](08-volume-and-slice/) | 怎样用解析体积和实际内核切片核对几何？ |
| [09 网格 R2S / Mesh R2S](09-mesh-r2s/) | 怎样只活化一块局部区域，在更大的区域统计光子剂量？ |

## 第一次打开

1. 下载并完整解压仓库，保留 `examples/tutorials/` 下的子目录。启动 Studio 桌面程序。例题随仓库提供，适用于 0.23.0。[下载仓库 ZIP](https://github.com/githubofWangLei/OpenMC-Project-Studio/archive/refs/heads/main.zip) · [下载 Studio](https://github.com/githubofWangLei/OpenMC-Project-Studio/releases/tag/v0.23.0)
2. **先配置几何预览**。在 **工程 → 环境配置** 找到 **cad_to_dagmc Python**，填可以导入 `numpy`、`scipy`、`vtkmodules` 的本机 Python 解释器路径。Windows 搭配 WSL 计算时，这一栏仍用 Windows 的 `python.exe`。Studio 0.23.0 用它绘制 XML 几何；留空时打开例题可能弹出几何重建错误。已有可用环境可直接选用。也可在启动 Studio 前设置环境变量 `STUDIO_DAGMC_PYTHON`。
3. 点 **文件 → 打开 .omcp**，选一题的工程。在 **工程 → 环境配置** 选同一 OpenMC 环境里的 Python 和可执行文件；Windows 用 WSL 时可点 **查找已安装的 WSL 内核**。点 **选择截面库索引**，选自己的 `cross_sections.xml`。本次计算用 OpenMC 0.15.3，索引含 H1、O16 等中子表及 H、O 光子表。活化和燃耗需要覆盖链中计算所需反应的中子表。公开库可从 OpenMC 下载，实际核数据文件的校验值见记录。[OpenMC 数据下载](https://openmc.org/data/) · [验收记录](verification.json)
4. 在 **工程配置** 选可写的输出目录。活化、D1S、两种 R2S 及燃耗工程已相对引用 `data/water-chain.xml`。若移动单个工程，可在 **输运 → 活化 / R2S → 选择活化链** 重新指定此文件。该教学链以 H1 和 O16 为初始核素，从 ENDF/B-VIII.1 快谱链裁剪得到。几何和材料不同的工程需选择匹配的新链。[数据来源与重建](data/README.md)
5. 打开相应题目的说明，按其指定的按钮运行。**运行 D1S**、**运行网格 R2S**、**按时间步运行输运耦合燃耗** 都有各自的入口。结束后从 **工程 → 运行日志** 定位此次任务目录，再点 **工程 → 打开计算结果**。为便于重做，可先将整套例题复制到自己的练习目录。

## 解读参考结果

- 参考计算采用水密度 1 g/cm³，H1:O16 原子数比 2:1，未设置水分子的热散射律。中子和光子例题的外球半径为 10 cm，停机计算的水球半径为 5 cm。所有长度均为 cm，OpenMC 能群边界单位为 eV。
- 12 批 × 每批 3000 粒子适合快速练习。通量和剂量表中的 ± 为本次计分的一个标准误差。R2S 光子标准误差只反映该阶段的计数统计；核数据、上游反应率和空间离散另行影响结果。活化/库存表列出计算值。
- D1S 和栅元 R2S 共用照射条件和 Tally 71。此处 R2S 把水球作为一个均匀活化区；网格 R2S 则只对中心 64 cm³ 激活。优先核对物理域、时间、单位和误差，再比较数字。
- 全链与截面索引必须配套。以本机 NNDC 索引直接替换成未裁剪的 3820 核素链时，额外载入的 Be7 表将部分任务的最高中子能量限制到 8.1 MeV，低于 14 MeV 辐照源。遇到相同报错请核对所选链和截面覆盖。

## English quick start

1. Download the repository ZIP and keep the tutorial folders together. Start Studio 0.23.0. Before opening the examples, set **Project → Environment → cad_to_dagmc Python** to a host Python with NumPy, SciPy and VTK. On Windows select a Windows executable for geometry preview even if the solver runs in WSL.
2. Choose **File → Open .omcp**, then configure the solver Python, OpenMC executable and cross-section index in **Project**. Choose a writable output directory. The shutdown and inventory lessons already reference the water teaching chain under `data/`. If you move just one project, browse to this chain again.
3. Follow the English walkthrough in the selected folder. Use its named run button, find the new run in the log and open the indicated output file. The ordinary transport, D1S, mesh R2S, and coupled depletion buttons launch different tasks.
4. The reference used OpenMC 0.15.3 with 12 batches of 3000 histories per transport calculation. Read the physical domain, time origin, units and uncertainty before comparing values. Uploaded reference statistics describe these teaching problems. A full-chain replacement also requires matching energy coverage for every loaded neutron table.

[完整中文手册](../../docs/manual/User-Guide.zh-CN.md) · [English user guide](../../docs/manual/User-Guide.en.md) · [OpenMC decay sources](https://docs.openmc.org/en/stable/usersguide/decay_sources.html) · [OpenMC variance reduction](https://docs.openmc.org/en/stable/usersguide/variance_reduction.html)
