# 05　MAGIC 中子权窗的生成与使用 / Generate, load and assess MAGIC neutron weight windows

**工程文件**　[05-magic-weight-windows.omcp](05-magic-weight-windows.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

在例 01 的同心水球上，以外壳 Tally 62 为观测量。对比无窗输运与加载权窗后的独立输运，同时检查相对误差和计算代价。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。

1. 先点 **文件 → 另存为** 留一份工作副本。到 **输运 → 减方差 → 普通输运** 关闭权窗，种子设为 501。运行常规输运，记下外壳 Tally 62 及其误差。
2. 在同页改选 **MAGIC 自动生成 → 仅生成权窗文件**，选择 neutron，网格 4×4×4，三轴范围均为 −10 至 10 cm，能量边界 0 和 2×10⁷ eV，种子 105。再次运行。打开 `weight-window-report.json` 检查正下限分箱并找到 `weight_windows.h5`。
3. 改选 **加载 weight_windows.h5**，选择刚生成的 HDF5，种子设为 502。保持 3000 粒子/批、12 批和 Tally 不变，运行后读外壳结果。按各次运行目录区分三次试算。

## 本机结果 / Reference run

| 设置 / Run | 外壳通量 / Flux (cm⁻² s⁻¹, ±1σ) | R | 有效批次 / Active (s) | FOM (s⁻¹) |
| --- | --- | --- | --- | --- |
| 无窗 / Analog | 2171 ± 12.1 | 0.555% | 0.287 | 1.13e+05 |
| 加载 / Loaded | 2180.4 ± 12.6 | 0.579% | 0.947 | 3.15e+04 |

权窗正下限 / Positive bins: 64/64.  |Δμ|/√(σ₁²+σ₂²) = 0.54.

本次外壳相对误差略有降低，但有效批次耗时增加，FOM 反而下降。覆盖率 100% 只说明权窗有值。用 FOM＝1/(R²t) 比较同一观测量；表中 t 取有效批次秒数，未计制窗时间。

## English walkthrough

Use outer-shell tally 62 in the concentric water model to compare independent analog and weight-window production runs at the same history count. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Save a working copy. In ordinary transport variance reduction, turn windows off, set seed 501 and run. Record outer-shell tally 62 and its uncertainty.
2. Select MAGIC, generation only, neutron, a 4×4×4 grid spanning −10 to 10 cm on each axis and energy edges 0 and 2e7 eV. Set seed 105 and run. Inspect the positive-bin count in `weight-window-report.json` and locate `weight_windows.h5`.
3. Select the file-loading option, browse to that HDF5, change the seed to 502 and run. Keep 3000 particles × 12 batches and the same scoring volume. Compare the analog and windowed production results.

Here the relative error falls slightly, but the increase in active-batch time reduces the FOM. Full bin coverage alone does not establish improved efficiency. FOM = 1/(R²t) uses active-batch seconds and excludes window generation.
