# 托卡马克热聚变网格源的运行依赖

应用携带两份未修改的 PyPI wheel。生成模型时，工作进程校验 SHA-256，将它们展开到临时目录。两份 wheel 均含上游 MIT 许可证全文及版权声明。OpenMC 环境还需提供 NumPy、SciPy、Matplotlib 和 endf。

| 软件包 | 版本 | SHA-256 | 来源 |
| --- | --- | --- | --- |
| openmc-plasma-source | 0.9.1 | `88c29ea5788452a03ee53d67ba756c2411a2da9629f31a028bf278c634d1b4c1` | [PyPI 发行文件](https://pypi.org/project/openmc-plasma-source/0.9.1/#files) |
| NeSST | 1.1.5 | `d36807bb2691a2fd16d3731f9130b6140379ffd286e1dfbeb241d538c3c64a02` | [PyPI 发行文件](https://pypi.org/project/NeSST/1.1.5/#files) |

“托卡马克热聚变网格源”使用上游 `tokamak_source` 的密度、温度和燃料剖面模型。上游将截面离散到 R、Z 网格，为每个单元产生反应率加权的中子谱。使用者可调整网格数和截面积分点数，检查离散化对结果的影响。[上游说明](https://github.com/fusion-energy/openmc-plasma-source) · [Fausser 等的模型论文](https://doi.org/10.1016/j.fusengdes.2012.02.025)

输运使用总权重为 1 的 OpenMC MeshSource。运行目录中的 `plasma-source.json` 保存上游模型发射率、等离子体体积、聚变功率和工程量换算所用的源率。每源中子结果按所选源率换算一次。
