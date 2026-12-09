# Water activation chain · 水活化教学链

`water-chain.xml` contains 23 nuclides reachable within three reduction levels from H1 and O16 in the OpenMC ENDF/B-VIII.1 fast-spectrum depletion chain. The tabulated reactions, decay properties and emission spectra originate from the evaluated data. OpenMC's `Chain.reduce` selected the entries. The N16 decay-photon spectrum is retained. Credit for the underlying evaluations belongs to their contributors and CSEWG, and for the processed depletion chain to the OpenMC data project. The Studio license covers the original tutorial materials. [OpenMC data and depletion chains](https://openmc.org/data/) · [NNDC ENDF/B-VIII.1](https://www.nndc.bnl.gov/endf-library/B-VIII.1/summary/)

从同目录上一级的 `prepare_water_chain.py` 可以重建该文件。在装有 OpenMC 0.15.3 的 Python 环境中，将官方 **ENDF/B-VIII.1 → Depletion Chains → Fast spectrum** 文件作为输入，选择一个新输出路径。原链和教学链的 SHA-256 记录在验收文件中。此裁剪只考虑例题的 H1、O16 初始成分和短时间历程；改变材料或研究长时间生成物时，应重新选择链及其覆盖范围。[本机验收记录](../verification.json)

```sh
python prepare_water_chain.py /path/to/chain_endfb81_fast.xml my-water-chain.xml
```

The command above is run from `examples/tutorials/`. It is optional. The five inventory and shutdown examples already reference the supplied teaching chain. Keep the tutorial directory structure when opening the projects. Supply your own compatible neutron and photon HDF5 cross sections.
