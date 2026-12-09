# 09　网格 R2S 与局部活化区域 / Mesh R2S for a local activation region

**工程文件**　[09-mesh-r2s.omcp](09-mesh-r2s.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

仍在 5 cm 水球中辐照并对整个球计分。这次只活化中心 [−2,2] cm 的立方体，分成 2×2×2 个等体积单元，在三个步末输运衰变光子。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。本题自带的水活化链在工程中已选好。若另存后链路径失效，重新选取教程目录中的 `data/water-chain.xml`。

1. 在 **输运 → 活化 / R2S** 选链，核对三步历程和步末勾选。在 **Tally** 核对全水球的光子剂量 Tally 71、体积 523.599 cm³。
2. 点 **工程 → 计算工具 → 求解与活化 → 空间网格**，核对维数 2、2、2，勾选指定边界，下界 −2,−2,−2 cm，上界 2,2,2 cm，材料体积采样为 12000。
3. 切到 **燃耗与停机光子 → 运行网格 R2S**。打开 `mesh-inventory.csv`，按 timeIndex 过滤并核对单元 0–7。到 `mesh-photons-1/`、`mesh-photons-2/`、`mesh-photons-3/` 各自的 `results/tally-results.csv` 读剂量。

## 本机结果 / Reference run

| 累计 / Elapsed (s) | 停机后 / Cooling (s) | Tally 71 (Sv/h, ±1σ) |
| --- | --- | --- |
| 30 | 0 | 0.010628 ± 1.35e-05 |
| 40 | 10 | 0.0040204 ± 5.1e-06 |
| 60 | 30 | 0.00057526 ± 7.3e-07 |

这个网格只覆盖 64 cm³ 的发光材料。探测体积仍为整球，因此不能把例 04 与例 09 的差异全部归于网格分辨率。

## English walkthrough

Irradiate the same 5 cm water sphere and score over the whole sphere. Activate only the central cube from −2 to 2 cm on each axis, split into 2×2×2 equal elements. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Select the chain and the three schedule endpoints. Confirm cell-averaged photon dose tally 71 over the whole sphere (523.599 cm³).
2. Open the solver and activation tool’s spatial mesh page. Use 2×2×2 elements, manual lower/upper bounds (−2,−2,−2)/(2,2,2) cm and 12000 material-volume samples.
3. Click **Run mesh R2S** on the depletion and shutdown-photon page. Inspect elements 0–7 for each time in `mesh-inventory.csv`. Read tally 71 from the results CSV in each `mesh-photons-N/` directory.

Only 64 cm³ contributes as activated source material here. The detector still covers the entire sphere; differences from example 04 reflect the changed activation extent as well as spatial resolution.
