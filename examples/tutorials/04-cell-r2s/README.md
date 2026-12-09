# 04　栅元 R2S 停机剂量 / Cell-based R2S shutdown dose

**工程文件**　[04-cell-r2s.omcp](04-cell-r2s.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

用与例 03 相同的水球、源、三步时间表和探测响应。先输运中子并计算栅元库存，再从栅元内的衰变光子源出发，对每个勾选的时刻单独输运光子。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。本题自带的水活化链在工程中已选好。若另存后链路径失效，重新选取教程目录中的 `data/water-chain.xml`。

1. 在 **输运 → 方案** 核对 **R2S 停机光子输运**。到 **活化 / R2S** 选链，确认活化栅元为 1，能群边界为 0、10⁶、2×10⁷ eV；三行步末剂量均打勾。
2. 在 **体积** 核对栅元 1 的体积，再在 **Tally** 检查 71 为光子 AP 剂量。到 **方案** 点 **运行前检查 → 运行当前流程**，在运行日志中观察中子、库存、光子三个阶段。
3. 打开 `workflow-results.json`，切换三个冷却时刻。进各自的 `activation-workflow/photon_transport/time_N/`，检查 `photon-source.json` 和 `results/tally-results.csv`。

## 本机结果 / Reference run

| 累计 / Elapsed (s) | 停机后 / Cooling (s) | Tally 71 (Sv/h, ±1σ) |
| --- | --- | --- |
| 30 | 0 | 0.016192 ± 5.19e-05 |
| 40 | 10 | 0.0061249 ± 1.96e-05 |
| 60 | 30 | 0.00087639 ± 2.81e-06 |

![D1S 和栅元 R2S / Dose after shutdown](../03-d1s/shutdown-dose.png)

本题将整个水球作为一个活化区。与 D1S 对比时须考虑栅元空间平均以及 D1S 直接活化近似；二者的差值不必落在光子输运标准误差内。

## English walkthrough

Use the same sphere, source, schedule and response as example 03. Compute the neutron field and cell inventory, then transport a decay-photon source at each requested endpoint. Open the project above using **File → Open .omcp** after completing the shared setup.

1. In **Transport**, select the R2S shutdown-photon workflow. Choose the chain and check activation cell 1, neutron group edges 0/1e6/2e7 eV and all three endpoint boxes.
2. Confirm the cell volume and AP photon dose tally 71. Run the preflight check and current workflow. Follow neutron transport, activation and photon transport in the log.
3. Open `workflow-results.json` and change the cooling time. Each `activation-workflow/photon_transport/time_N/` has its own `photon-source.json` and normalized tally CSV.

This exercise uses one activation cell for the sphere. Spatial averaging and the D1S direct-activation approximation can affect the difference between methods beyond the photon counting error.
