# 06　独立活化、活度与衰变热 / Independent activation, activity and decay heat

**工程文件**　[06-cell-activation.omcp](06-cell-activation.omcp) · [首次使用与核数据 / Setup](../README.md) · [实际验收数据 / Reference data](../verification.json)

## 计算问题

以半径 5 cm 的水球说明关源后的库存变化。中子输运给出初始材料中的群通量和反应截面，活化计算给出各步末的活度与衰变热。

## 在 Studio 中操作

按首次使用说明配置环境，点 **文件 → 打开 .omcp**，选本目录的工程。本题自带的水活化链在工程中已选好。若另存后链路径失效，重新选取教程目录中的 `data/water-chain.xml`。

1. 在 **输运 → 方案** 选 **栅元活化与冷却**。在 **活化 / R2S** 选链、核对活化栅元 1 和两能群；在 **体积** 核对 523.599 cm³。
2. 在时间表核对 10¹⁰ n/s 辐照 30 s 后，先冷却 10 s，再冷却 20 s。点 **运行前检查 → 运行当前流程**。
3. 打开 `activation-results.json`，选择栅元 1，先看 **活度 / Bq**，再切到 **衰变热 / W**。用 `activation-workflow/activation/depletion_results.h5` 进一步检查库存。

## 本机结果 / Reference run

| 累计 / Elapsed (s) | 活度 / Activity (Bq) | 衰变热 / Decay heat (W) |
| --- | --- | --- |
| 0.0 | 0 | 0 |
| 30.0 | 5.8626e+07 | 6.8179e-05 |
| 40.0 | 2.2176e+07 | 2.579e-05 |
| 60.0 | 3.1731e+06 | 3.6902e-06 |

输出中 0 s 为初态，30 s 为辐照结束。表中活度为栅元总量。库存积分使用初始输运反应率，活度表未传播这些反应率的蒙卡误差。

## English walkthrough

Follow the inventory of a 5 cm water sphere. Initial neutron transport supplies group fluxes and microscopic cross sections; inventory integration gives activity and decay heat. Open the project above using **File → Open .omcp** after completing the shared setup.

1. Select cell activation and cooling, choose a chain and select cell 1. Check the two-group edges and effective cell volume (523.599 cm³).
2. Verify 30 s at 10¹⁰ n/s followed by 10 s and 20 s at zero source. Run the preflight check and the current workflow.
3. Open `activation-results.json`, select cell 1 and switch between activity in Bq and decay heat in W. The inventory HDF5 is under `activation-workflow/activation/`.

Time zero is the initial state; 30 s is the end of irradiation. Activity is the cell total. The inventory table uses initial transport rates and does not propagate their Monte Carlo uncertainty.
