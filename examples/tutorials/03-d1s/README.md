# 03　D1S 多冷却时刻光子剂量率 / D1S at three cooling times

**工程文件**　[03-d1s.omcp](03-d1s.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

半径 5 cm 水球中心为 14 MeV 各向同性中子源，按 10¹⁰ n/s 辐照 30 s。用一次耦合输运及母核素时间修正，求整个水球内平均的光子有效剂量率（ICRP-116，AP）。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。本题自带的水活化链在工程中已选好。若另存后链路径失效，重新选取教程目录中的 `data/water-chain.xml`。

1. 在 **输运 → 活化 / R2S** 选择含衰变光子谱的链。核对 30 s 辐照、10 s 冷却、20 s 冷却三行。冷却行源率为 0，三行均勾选 **步末剂量**。
2. 在 **输运 → 体积** 核对栅元 1 为 523.599 cm³；在 **Tally** 检查 71 为栅元 1 的光子剂量响应。点 **工程 → 计算工具 → 求解与活化 → 燃耗与停机光子 → 运行 D1S**。
3. 任务结束后打开 `d1s-responses.csv`。在查看器的 **D1S 计算时刻** 依次选第 1、2、3 步，查看 71 的均值、标准误差和单位。可在 `d1s-time-factors.json` 查各母核素的修正因子。

## 本机结果 / Reference run

| 累计 / Elapsed (s) | 停机后 / Cooling (s) | Tally 71 (Sv/h, ±1σ) |
| --- | --- | --- |
| 30 | 0 | 0.019032 ± 0.000178 |
| 40 | 10 | 0.0071992 ± 6.73e-05 |
| 60 | 30 | 0.0010301 ± 9.63e-06 |

![D1S 和栅元 R2S / Dose after shutdown](shutdown-dose.png)

累计 40 s 表示停机后 10 s。先选时间再读剂量；结果已含辐照源强。各时刻使用同一次输运计数，时间点之间存在统计相关性。

## English walkthrough

Irradiate a 5 cm radius water sphere for 30 s using a central 14 MeV neutron source at 10¹⁰ n/s. Use D1S parent corrections for the cell-averaged ICRP-116 AP photon dose response. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Choose a decay-photon chain under **Transport → Activation / R2S**. Check the 30 s irradiation and two zero-rate cooling steps of 10 s and 20 s. Request a dose at all three endpoints.
2. Check cell 1 volume (523.599 cm³) and photon response 71. In the Project calculation tools, open the solver and activation dialog, go to its depletion and shutdown-photon page and click **Run D1S**.
3. Open `d1s-responses.csv` in the results viewer, select each D1S time index and inspect tally 71. The parent corrections are in `d1s-time-factors.json`.

Elapsed 40 s means 10 s after shutdown. The response already includes the source rate. All times use the same underlying transport histories and are statistically correlated.
