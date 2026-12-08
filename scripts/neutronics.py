"""Neutronics configuration, response construction and runtime readiness checks.

Transport definitions stay in OpenMC objects. This module never substitutes a
display mesh or a bounding-box volume for the calculation geometry.
"""
import copy
import hashlib
import math
import os
import re
import subprocess
from pathlib import Path


def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def finite_positive(value, label, allow_zero=False):
    value = float(value)
    if not math.isfinite(value) or (value < 0 if allow_zero else value <= 0):
        raise ValueError(label + ' must be ' + ('nonnegative' if allow_zero else 'positive'))
    return value


def expand_responses(items, openmc):
    rows = copy.deepcopy(items)
    for row in rows:
        response = row.get('response', {})
        if response.get('kind') == 'dose':
            particle = response.get('particle', 'neutron')
            energy, factors = openmc.data.dose_coefficients(
                particle, geometry=response.get('geometry', 'AP'),
                data_source=response.get('standard', 'icrp116'))
            row['scores'] = ['flux']
            row['filters'] = [f for f in row.get('filters', [])
                              if f['type'] not in ('particle', 'energyfunction')]
            row['filters'] += [dict(type='particle', bins=[particle]),
                               dict(type='energyfunction', energy=energy.tolist(),
                                    y=factors.tolist(), interpolation='linear-linear')]
    return rows


def configure_magic(settings, variance, particle, openmc):
    from tally_support import make_mesh
    if not hasattr(openmc, 'WeightWindowGenerator'):
        raise ValueError('This OpenMC runtime does not provide WeightWindowGenerator')
    mesh = make_mesh(variance['mesh'], openmc)
    energy = variance.get('energyBounds') or None
    if energy is not None and (len(energy) < 2 or any(not math.isfinite(e) or e < 0 for e in energy)
                               or any(a >= b for a, b in zip(energy, energy[1:]))):
        raise ValueError('MAGIC 权窗能群边界须为至少两个严格递增的非负有限值')
    settings.weight_windows_file = None
    settings.weight_windows = []
    apply_during_run = variance.get('onTheFly', True)
    active_batches = settings.batches - (settings.inactive or 0)
    settings.weight_window_generators = [openmc.WeightWindowGenerator(
        mesh, energy_bounds=energy, particle_type=particle, method='magic', max_realizations=active_batches,
        update_interval=1 if apply_during_run else active_batches, on_the_fly=apply_during_run)]
    settings.weight_windows_on = apply_during_run


def transport_scope(cfg):
    task = cfg.get('toolTask')
    if task:
        if task == 'solver-d1s':
            return 'd1s'
        if task in ('solver-mesh-r2s', 'solver-instance-r2s'):
            return 'r2s'
        return 'transport'
    return cfg.get('neutronics', {}).get('workflow', 'transport')


def transport_variance(cfg):
    """Select the settings for the actual task, including pre-v0.22 global defaults."""
    variance = cfg.get('neutronics', {}).get('variance') or {}
    scope = transport_scope(cfg)
    if scope in ('activation', 'd1s'):
        plan = variance.get(scope) or {}
        if plan.get('mode', 'ordinary') != 'ordinary':
            if scope == 'activation' and plan.get('mode') == 'magic' and plan.get('particle', 'neutron') != 'neutron':
                raise ValueError('栅元活化的辐照阶段只支持生成中子权窗')
            return plan
        if scope == 'activation' and variance.get('mode') == 'magic' and variance.get('particle', 'neutron') != 'neutron':
            return {'mode':'off'}
    if scope == 'r2s':
        generators = variance.get('r2sGenerators') or {}
        neutron_override = variance.get('r2sNeutronFile') or generators.get('neutron')
        photon_override = variance.get('r2sPhotonFile') or generators.get('photon') or variance.get('r2sPhotonSteps')
        if neutron_override and photon_override:
            return {'mode':'off'}
        if variance.get('r2sBase') == 'model':
            return {'mode':'inherit'}
        if (variance.get('mode') == 'import' and not variance.get('file')
                and any(variance.get(k) for k in ('r2sNeutronFile','r2sPhotonFile','r2sGenerators','r2sPhotonSteps'))):
            return {'mode':'off'}
    return variance


def apply_settings(model, cfg, openmc, dagmc_ids=()):
    from tally_support import make_mesh
    options = cfg.get('neutronics', {})
    variance = transport_variance(cfg)
    scope = transport_scope(cfg)
    mode = variance.get('mode') or 'inherit'
    if scope in ('activation', 'd1s'):
        model.settings.photon_transport = scope == 'd1s'
    if mode == 'import':
        path = Path(variance.get('file', ''))
        if not path.is_file():
            raise ValueError('Weight-window file is missing: ' + str(path))
        model.settings.weight_windows_file = str(path)
        model.settings.weight_windows_on = True
        model.settings.weight_window_generators = []
        model.settings.weight_windows = []
    elif mode == 'magic':
        configure_magic(model.settings, variance, variance.get('particle', 'neutron'), openmc)
    elif mode == 'off':
        model.settings.weight_window_generators = []
        model.settings.weight_windows = []
        model.settings.weight_windows_file = None
        model.settings.weight_windows_on = False
    elif mode != 'inherit':
        raise ValueError('Unknown variance-reduction mode: ' + mode)
    if scope in ('activation', 'd1s') and mode in ('inherit','import'):
        from solver_tasks import _transport_window_file
        settings = model.settings
        if scope == 'activation':
            settings.weight_windows = [w for w in settings.weight_windows if w.particle_type == 'neutron']
            settings.weight_window_generators = [g for g in settings.weight_window_generators if g.particle_type == 'neutron']
        if settings.weight_windows_file:
            path = _transport_window_file(settings.weight_windows_file, 'neutron' if scope == 'activation' else None,
                                          required=mode == 'import', directory=scope+'-weight-windows')
            if path and path.is_relative_to(Path.cwd()):
                path = path.relative_to(Path.cwd())
            settings.weight_windows_file = path
        if not (settings.weight_windows_file or settings.weight_windows or settings.weight_window_generators):
            settings.weight_windows_on = False
    entropy = options.get('entropyMesh')
    if entropy and scope == 'transport':
        if model.settings.run_mode != 'eigenvalue':
            raise ValueError('Entropy mesh requires an eigenvalue calculation')
        model.settings.entropy_mesh = make_mesh(entropy, openmc)
    cells = model.geometry.get_all_cells()
    for key, volume in options.get('cellVolumes', {}).items():
        ident = int(key)
        value = finite_positive(volume, 'Cell volume')
        cell = cells.get(ident)
        if cell is not None:
            cell.volume = value
        elif ident not in dagmc_ids:
            raise ValueError('Volume refers to a missing cell: ' + key)
        # DAGMC mesh cells are materialized by the kernel. Their user-supplied
        # effective volumes and errors remain in project.json for normalization.
    return model


def schedule(options, *, value_key='sourceRate', power=False):
    factors = {'s': 1, 'min': 60, 'h': 3600, 'd': 86400, 'a': 365.25 * 86400}
    times, rates = [], []
    for row in options.get('schedule', []):
        if row.get('unit', 's') not in factors:
            raise ValueError('Unsupported schedule time unit')
        duration = finite_positive(row['duration'], 'Step duration') * factors[row.get('unit', 's')]
        times.append(finite_positive(duration, 'Step duration in seconds'))
        if power:
            rates.append(finite_positive(row[value_key], 'Step power (W)', True))
        else:
            base = finite_positive(row[value_key], 'Base neutron source rate', True)
            multiplier = finite_positive(row.get('relativeStrength', 1), 'Relative source strength', True)
            rates.append(finite_positive(base * multiplier, 'Effective neutron source rate', True))
    if not times or not any(rates):
        quantity = 'power' if power else 'effective neutron source rate'
        raise ValueError(f'The irradiation schedule needs at least one step with nonzero {quantity}')
    return times, rates


def dose_step_indices(rows, legacy_indices=None):
    """Return 1-based inventory indices for the active history."""
    if any('doseAtEnd' in row for row in rows):
        if any(not isinstance(row.get('doseAtEnd', False), bool) for row in rows):
            raise ValueError('步末剂量须为布尔值')
        indices = [i for i, row in enumerate(rows, 1) if row.get('doseAtEnd', False)]
        if not indices:
            raise ValueError('请在所用时间表至少勾选一个“步末剂量”')
    else:
        # Both an omitted list and an empty list meant the final step in legacy projects.
        indices = legacy_indices or [len(rows)]
    if any(type(i) is not int or not 1 <= i <= len(rows) for i in indices):
        raise ValueError('光子计算时刻须在所用辐照历史的第 1 至最后一步之间')
    return list(dict.fromkeys(indices))


def preflight(model, cfg, transport=True):
    import openmc
    import numpy as np
    import h5py
    issues = []
    def issue(level, scope, message):
        issues.append(dict(level=level, scope=scope, message=message))
    options = cfg.get('neutronics', {})
    capabilities = {'openmc': openmc.__version__}
    if transport:
        executable = os.environ.get('OMCP_OPENMC') or cfg.get('openmc') or 'openmc'
        try:
            # An MPI-enabled executable initializes the runtime even for --version.
            # On WSL a cold start may exceed 15 s before the version is printed.
            check = subprocess.run([executable, '--version'], capture_output=True, text=True, timeout=90, check=True)
            details = check.stdout + check.stderr
            version = re.search(r'OpenMC version\s+(\d+\.\d+\.\d+)', details)
            capabilities['executable'] = dict(path=executable, description=details.strip(),
                mpi=bool(re.search(r'MPI enabled:\s+yes', details)),
                dagmc=bool(re.search(r'DAGMC support:\s+yes', details)))
            if version and version[1] != '.'.join(openmc.__version__.split('.')[:3]):
                issue('error', 'runtime', f'Python OpenMC {openmc.__version__} and executable {version[1]} do not match')
        except Exception as exc:
            if cfg.get('engine', 'subprocess') == 'subprocess' or options.get('workflow') == 'r2s':
                issue('error', 'runtime', 'Cannot inspect OpenMC executable: ' + str(exc))
    if cfg.get('engine') == 'library':
        try:
            import openmc.lib as lib
            capabilities['dagmc'] = bool(lib._dagmc_enabled())
        except Exception as exc:
            capabilities['libraryError'] = str(exc)
            issue('error', 'runtime', 'libopenmc cannot be loaded: ' + str(exc))
    elif 'executable' in capabilities:
        capabilities['dagmc'] = capabilities['executable']['dagmc']
    dagmc_enabled = capabilities.get('dagmc') if cfg.get('engine') == 'library' else capabilities.get('executable', {}).get('dagmc')
    uses_dagmc = any(isinstance(universe, openmc.DAGMCUniverse)
                     for universe in model.geometry.get_all_universes().values())
    if transport and uses_dagmc and not dagmc_enabled:
        issue('error', 'geometry', 'Selected OpenMC backend has no DAGMC support')
    used = model.geometry.get_all_materials()
    if uses_dagmc:
        used = {m.id: m for m in model.materials}
    xs = model.materials.cross_sections or openmc.config.get('cross_sections')
    libraries = {}
    source_particles = {getattr(s, 'particle', None) for s in model.settings.source}
    neutron_needed = model.settings.run_mode == 'eigenvalue' or source_particles != {'photon'} or options.get('workflow') in ('activation', 'r2s')
    if transport and model.settings.energy_mode == "multi-group":
        from solver_tasks import check_multigroup
        issues.extend(check_multigroup(model))
    elif transport:
        if not xs or not Path(xs).is_file():
            issue('error', 'cross_sections', 'cross_sections.xml is not readable in the selected runtime')
        else:
            try:
                library = openmc.data.DataLibrary.from_xml(xs)
                for record in library:
                    for nuclide in record['materials']:
                        libraries[(record['type'], nuclide)] = record['path']
                for material in used.values():
                    if material.get_mass_density() <= 0:
                        issue('error', f'material:{material.id}', 'Material has no positive mass density')
                    temperature = material.temperature
                    if temperature is None:
                        temperature = (model.settings.temperature or {}).get('default', 293.6)
                    for nuclide in material.get_nuclides():
                        if not neutron_needed:
                            break
                        path = libraries.get(('neutron', nuclide))
                        if not path or not Path(path).is_file():
                            issue('error', f'material:{material.id}/{nuclide}', 'Neutron cross sections are missing')
                            continue
                        try:
                            with h5py.File(path, 'r') as data:
                                group = data.get(nuclide)
                                temperatures = [] if group is None or 'kTs' not in group else [float(v[()]) / openmc.data.K_BOLTZMANN for v in group['kTs'].values()]
                            if temperatures:
                                settings = model.settings.temperature or {}
                                method = settings.get('method', 'nearest')
                                tolerance = settings.get('tolerance', 10.0)
                                valid = min(abs(t - temperature) for t in temperatures) <= tolerance
                                if method == 'interpolation':
                                    valid = min(temperatures) <= temperature <= max(temperatures) or valid
                                if not valid:
                                    issue('error', f'material:{material.id}/{nuclide}', f'Temperature {temperature:g} K is outside available data {temperatures}')
                        except Exception as exc:
                            issue('error', nuclide, 'Cannot inspect nuclear data: ' + str(exc))
                    for name, fraction in material._sab:
                        path = libraries.get(('thermal', name))
                        if not path or not Path(path).is_file():
                            issue('error', f'material:{material.id}', 'Thermal-scattering data missing: ' + name)
                    if model.settings.photon_transport or options.get('workflow') == 'r2s':
                        for nuclide in material.get_nuclides():
                            symbol = openmc.data.ATOMIC_SYMBOL[openmc.data.zam(nuclide)[0]]
                            path = libraries.get(('photon', symbol))
                            if not path or not Path(path).is_file():
                                issue('error', f'material:{material.id}', 'Photon data missing: ' + symbol)
            except Exception as exc:
                issue('error', 'cross_sections', str(exc))
    cells = model.geometry.get_all_cells()
    workflow = options.get('workflow', 'transport')
    if workflow in ('activation', 'r2s') or cfg.get('toolTask') in ('solver-mesh-r2s', 'solver-instance-r2s'):
        from activation_groups import activation_energies
        try:
            activation_energies(options)
        except ValueError as exc:
            issue('error', 'activation', str(exc))
    if workflow in ('activation', 'r2s') and any(p not in (None, 'neutron') for p in source_particles):
        issue('error', 'activation', 'Activation requires neutron-only irradiation sources')
    if model.settings.run_mode == 'eigenvalue' and options.get('sourceRate', 0):
        issue('warning', 'normalization', 'Eigenvalue source rate must be independently derived from power/fission normalization; particles per batch is not a physical rate')
    if workflow in ('activation', 'r2s'):
        import openmc.deplete as deplete
        capabilities['r2s'] = hasattr(deplete, 'R2SManager')
        if not capabilities['r2s']:
            issue('error', 'activation', 'This runtime has no R2SManager; select a compatible OpenMC environment')
        if model.settings.run_mode != 'fixed source':
            issue('error', 'activation', 'Activation/R2S workflow requires fixed-source mode')
        try:
            schedule(options)
            chain_path = Path(options.get('chainFile', ''))
            if not chain_path.is_file():
                raise ValueError('A readable depletion chain XML is required')
            chain = deplete.Chain.from_xml(chain_path)
            available = set(chain.nuclide_dict)
            if workflow == 'r2s' and not any('photon' in nuclide.sources for nuclide in chain.nuclides):
                raise ValueError('The depletion chain contains no decay-photon spectra')
            no_reaction_data = [n.name for n in chain.nuclides if n.reactions and ('neutron', n.name) not in libraries]
            if no_reaction_data and transport:
                issue('warning', 'activation_data', f'{len(no_reaction_data)} chain nuclides with reaction paths have no neutron data in this library; verify coverage for reachable products: ' + ', '.join(no_reaction_data[:20]))
            domains = options.get('activationCells', [])
            if not domains:
                raise ValueError('Select at least one activation cell')
            from activation_regions import activation_regions
            regions = activation_regions(model, cfg, [dict(cell=i) for i in domains], workflow == 'r2s')
            materials = {m.id:m for m in model.materials}
            for mid in {r['materialId'] for r in regions}:
                missing = set(materials[mid].get_nuclides()) - available
                if missing:
                    raise ValueError(f'材料 {mid} 的核素不在活化链中：{sorted(missing)}')
            if workflow == 'r2s':
                dose_step_indices(options['schedule'], options.get('photonTimeIndices'))
            if workflow == 'r2s' and not any(t.get('response', {}).get('particle') == 'photon' for t in cfg.get('tallies', [])):
                raise ValueError('R2S requires at least one photon response tally')
        except Exception as exc:
            issue('error', 'activation', str(exc))
    if model.settings.run_mode == 'eigenvalue' and not model.settings.inactive:
        issue('warning', 'settings', 'No inactive batches: confirm fission-source convergence')
    ranks = int(options.get('mpiRanks', 1))
    if ranks > 1:
        import shutil
        if cfg.get('engine', 'subprocess') != 'subprocess' or workflow != 'transport':
            issue('error', 'runtime', 'MPI ranks are currently supported by the standard transport backend only')
        if not shutil.which('mpiexec'):
            issue('error', 'runtime', 'mpiexec is not found in the selected runtime')
        if transport and not capabilities.get('executable', {}).get('mpi'):
            issue('error', 'runtime', 'Selected OpenMC executable was built without MPI')
    if not model.tallies:
        issue('warning', 'tallies', 'No response tallies are configured')
    issue('info', 'geometry', 'Configuration checks do not certify all-space geometry: use geometry-debug and review coverage/lost-particle reports')
    # De-duplicate e.g. photon elements present in several isotopes.
    issues = list({(x['level'], x['scope'], x['message']): x for x in issues}.values())
    return dict(state='blocked' if any(i['level'] == 'error' for i in issues) else 'ready',
                capabilities=capabilities, issues=issues, nuclearData=str(xs or ''),
                settings=dict(mode=model.settings.run_mode, particles=model.settings.particles,
                              batches=model.settings.batches, inactive=model.settings.inactive,
                              photonTransport=model.settings.photon_transport),
                geometryMode=cfg.get('geometryMode'), workflow=workflow)
