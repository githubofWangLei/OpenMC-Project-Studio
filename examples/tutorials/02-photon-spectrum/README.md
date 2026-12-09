# 02　光子输运与散射能谱 / Photon transport and scattering spectrum

**工程文件**　[02-photon-spectrum.omcp](02-photon-spectrum.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

中心点源发射 662 keV 光子，强度 10⁶ 光子/s。沿用半径 8 cm 的水内球及 8–10 cm 的水壳，观察散射如何将光子移入较低能群。计分量是外壳内按能量积分的光子通量。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。

1. 在 **粒子源** 双击源，核对粒子为 photon、单能 662000 eV。到 **输运 → 运行参数** 确认 **耦合光子输运** 为 true。截面索引须包含 H、O 的光子数据。
2. 在 **Tally** 双击 64，检查栅元 2 和能量边界。到 **输运 → 方案** 运行前检查，然后运行常规输运。
3. 打开 `results/tally-results.csv` 或用查看器选 Tally 64。读出五个能群并求和，与无能量分箱的外壳 Tally 62 对比。

## 本机结果 / Reference run

| 能群 / Energy group (keV) | 外壳光子通量 / Shell flux (cm⁻² s⁻¹, ±1σ) |
| --- | --- |
| 0–100 | 105.63 ± 3.49 |
| 100–300 | 391.25 ± 3 |
| 300–600 | 254.23 ± 2.6 |
| 600–661 | 47.283 ± 1.26 |
| 661–663 | 456.85 ± 1.78 |

![外壳光子能谱 / Shell photon spectrum](photon-spectrum.png)

最高能群含源能量；低能群有响应表明散射后仍有光子进入外壳。作单位能量谱时还须除以各群宽。

## English walkthrough

An isotropic 662 keV point source emits 10⁶ photons/s into concentric water cells of radii 8 and 10 cm. Measure group-integrated photon flux in the outer shell. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Double-click the source in **Sources** and verify photon and 662000 eV. Enable photon transport in the transport parameters. The index must contain photoatomic H and O.
2. Open tally 64 and inspect its cell and energy filters. Run the preflight check, then the standard transport workflow.
3. Open `results/tally-results.csv` or select tally 64 in the viewer. Sum its five group-integrated fluxes and compare with shell tally 62.

The top group contains the source line. Positive lower groups show scattered photons. Divide by each bin width to obtain a spectrum per unit energy.
