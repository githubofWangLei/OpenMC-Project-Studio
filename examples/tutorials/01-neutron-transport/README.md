# 01　中子定源输运与空间通量 / Neutron transport and spatial flux

**工程文件**　[01-neutron-transport.omcp](01-neutron-transport.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

求水球中心 2 MeV 各向同性点源在内球和外壳产生的平均中子通量，并查看通量在三维网格上的分布。半径 8 cm 以内为栅元 1，8–10 cm 为栅元 2，半径 10 cm 处为真空边界；两层均为密度 1 g/cm³ 的水。源率为 10⁶ n/s。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。

1. 点 **粒子源**，双击源条目，核对 neutron、点源、各向同性和 2×10⁶ eV。在 **Tally** 双击 61、62 查看两栅元的 flux，63 使用覆盖整个水球的 10×10×10 网格。
2. 点 **输运 → 运行参数**，核对 fixed source、每批 3000 粒子、12 批。到 **方案** 点 **运行前检查 → 运行当前流程**。
3. 点 **工程 → 打开计算结果**，选本次目录的 `results/results.json`。响应表中分别选 61、62；在网格结果中选 63，旋转模型或用切片查看球心附近。

## 本机结果 / Reference run

| 栅元 / Cell | 通量 / Flux (cm⁻² s⁻¹, ±1σ) |
| --- | --- |
| 1 | 9161.1 ± 70.2 |
| 2 | 2163.2 ± 13.6 |

![中子网格通量 / Neutron mesh flux](mesh-flux.png)

用原始径迹长度均值乘源率再除以对应栅元体积，可复核表中单位。网格在真空边界外有零值。

## English walkthrough

Measure the flux from a 2 MeV isotropic point source (10⁶ n/s) in a water core (r < 8 cm) and shell (8–10 cm). Both cells use water at 1 g/cm³. The outer surface is a vacuum boundary. Open the project above using **File → Open .omcp** after completing the shared setup.

1. In **Sources**, double-click the source and check neutron, point, isotropic and 2×10⁶ eV. In **Tallies**, inspect cell tallies 61/62 and mesh tally 63.
2. Under **Transport → Run parameters**, verify fixed source, 3000 particles per batch and 12 batches. In the workflow panel click **Preflight Check**, then run the current workflow.
3. Open the run’s `results/results.json` from the Project menu. Compare responses 61/62, then rotate or slice mesh tally 63.

Check the normalization by multiplying the raw track length per source particle by the emission rate and dividing by the cell volume. Mesh bins outside the sphere can be zero.
