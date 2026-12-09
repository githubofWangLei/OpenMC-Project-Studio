# 07　固定源耦合燃耗与核素库存 / Fixed-source coupled depletion

**工程文件**　[07-coupled-depletion.omcp](07-coupled-depletion.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

对水材料采用固定中子源率归一化和 Predictor 积分器，在各辐照步更新输运反应率，跟踪氮-16 原子数及冷却衰减。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。本题自带的水活化链在工程中已选好。若另存后链路径失效，重新选取教程目录中的 `data/water-chain.xml`。

1. 点 **工程 → 计算工具 → 求解与活化 → 材料与时间表**，核对材料 1 已参与燃耗、材料总体积为 523.599 cm³。专业时间表留空，沿用输运页三步历程。
2. 在 **输运 → 活化 / R2S** 选链。回到专业工具的 **燃耗与停机光子** 页，选 **固定中子源率** 和 Predictor，点 **按时间步运行输运耦合燃耗**。
3. 打开 `depletion-inventory.csv`，筛选 material=1、nuclide=N16，按 time_s 排序。用 `depletion_results.h5` 检查库存历史或作为续算起点。

## 本机结果 / Reference run

| 累计 / Elapsed (s) | N16 原子数 / Atoms |
| --- | --- |
| 30.0 | 6.0317e+08 |
| 40.0 | 2.2816e+08 |
| 60.0 | 3.2646e+07 |

以 atoms 为单位核对库存。冷却段可用 N(t)/N(停机) 检查短寿命核素的衰减；初态零库存核素可能省略该行。

## English walkthrough

Use source-rate normalization and Predictor integration to couple transport to the evolving water composition. Follow the nitrogen-16 atom inventory through shutdown. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Open Project’s solver and activation tool. On the materials/schedule page, check burn material 1 and its total volume (523.599 cm³). Leave the separate solver schedule empty to use the three transport-panel steps.
2. Choose the chain under Transport → Activation / R2S. On the depletion and shutdown-photon tool page choose source-rate normalization and Predictor, then start coupled depletion.
3. Filter `depletion-inventory.csv` for material 1 and N16 and sort by time. Retain `depletion_results.h5` for the full inventory or a continuation.

The inventory unit is atoms. Compare N(t)/N(shutdown) during cooling. Zero-inventory nuclides can be omitted at the initial time.
