"""Neutron energy bins for the continuous-energy transport feeding independent activation."""
from pathlib import Path
from sys import float_info


def activation_energies(options):
    """Return the OpenMC energies argument from the persisted neutronics settings."""
    groups = options.get('activationEnergyGroups')
    if groups is None:
        return None
    if isinstance(groups, str):
        from openmc.mgxs import GROUP_STRUCTURES
        if groups not in GROUP_STRUCTURES:
            raise ValueError(f'当前 OpenMC 不支持活化中子群结构 {groups!r}')
        return groups
    invalid = '活化中子能群至少需要两个有限、非负、严格递增的 eV 边界'
    if (not isinstance(groups, list) or len(groups) < 2 or
            any(type(x) not in (float, int) or not 0 <= x <= float_info.max for x in groups)):
        raise ValueError(invalid)
    edges = [float(x) for x in groups]
    if any(upper <= lower for lower, upper in zip(edges, edges[1:])):
        raise ValueError(invalid)
    return edges


def prepare_activation_data(fluxes, micros, folder, *, saved_by_manager=False):
    """Set empty-bin contributions to zero before storing data or integrating inventory."""
    import numpy as np
    from openmc.deplete import write_microxs_hdf5

    has_empty_groups = False
    for flux, micro in zip(fluxes, micros, strict=True):
        if not np.isfinite(flux).all() or (flux < 0).any():
            raise ValueError('活化中子群通量含有无效数值')
        empty = flux == 0
        if empty.any():
            # OpenMC 0.15.3 direct MicroXS only fills RR / flux for nonzero flux.
            # Its empty bins otherwise contain uninitialized values (possibly NaN).
            micro.data[..., empty] = 0.
            has_empty_groups = True
        if not np.isfinite(micro.data).all():
            raise ValueError('有中子通量的能群含有无效的活化微观截面')

    folder = Path(folder)
    folder.mkdir(exist_ok=True, parents=True)
    if not saved_by_manager:
        np.save(folder / 'fluxes.npy', fluxes)
    if not saved_by_manager or has_empty_groups:
        write_microxs_hdf5(micros, folder / 'micros.h5')
