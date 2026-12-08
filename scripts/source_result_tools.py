"""Surface banks, track inspection and filter-preserving mesh exports for OpenMC."""
import csv
import importlib.util
from functools import lru_cache
import hashlib
import json
import math
import re
import sys
import tempfile
import zipfile
from pathlib import Path
from types import SimpleNamespace

import h5py
import numpy as np
import openmc

from neutronics import digest
from runtime_support import run_subprocess, write_json

PLASMA_WHEELS = {
    'openmc_plasma_source-0.9.1-py3-none-any.whl': '88c29ea5788452a03ee53d67ba756c2411a2da9629f31a028bf278c634d1b4c1',
    'nesst-1.1.5-py3-none-any.whl': 'd36807bb2691a2fd16d3731f9130b6140379ffd286e1dfbeb241d538c3c64a02',
}
PLASMA_PARAMS = ('major_radius','minor_radius','elongation','triangularity','ion_density_centre',
                 'ion_density_peaking_factor','ion_density_pedestal','ion_density_separatrix','ion_temperature_centre',
                 'ion_temperature_peaking_factor','ion_temperature_beta','ion_temperature_pedestal',
                 'ion_temperature_separatrix','pedestal_radius','shafranov_factor','start_angle','rotation_angle')


@lru_cache(maxsize=1)
def _plasma_backend():
    folder = Path(__file__).resolve().parent/'plasma_deps'
    missing = [name for name in ('numpy','scipy','matplotlib','endf') if importlib.util.find_spec(name) is None]
    if missing:
        raise ValueError('The OpenMC Python environment needs: '+', '.join(missing))
    temp = tempfile.TemporaryDirectory(prefix='openmc-studio-plasma-')
    try:
        for name, expected in PLASMA_WHEELS.items():
            wheel = folder/name
            if not wheel.is_file() or digest(wheel) != expected:
                raise ValueError(f'Pinned plasma model dependency missing or damaged: {name}')
            with zipfile.ZipFile(wheel) as archive:
                archive.extractall(temp.name)
        # NeSST reads its packaged tables as local files. Keep them alive for
        # the duration of this worker process without changing its installation.
        sys.path.insert(0,temp.name)
        try:
            from openmc_plasma_source import tokamak_source
            import NeSST
            if not all(Path(sys.modules[n].__file__).resolve().is_relative_to(temp.name)
                       for n in ('NeSST','openmc_plasma_source')):
                raise ValueError('An incompatible plasma module was already imported; use a fresh worker')
        finally:
            sys.path.remove(temp.name)
        return temp, tokamak_source
    except Exception:
        temp.cleanup()
        raise


def _plasma_signature(opts):
    values = {k: v for k,v in opts.items() if k.startswith('plasma_')}
    return hashlib.sha256(json.dumps(values,sort_keys=True,separators=(',',':')).encode()).hexdigest()


def _plasma_model(model, cfg, opts):
    _, generate = _plasma_backend()
    params = {k: float(opts['plasma_'+k]) for k in PLASMA_PARAMS}
    if not all(math.isfinite(v) for v in params.values()):
        raise ValueError('Nonfinite plasma input')
    params['mode'] = str(opts.get('plasma_mode','H')).upper()
    fraction = float(opts.get('plasma_D', .5))
    if not 0 <= fraction <= 1:
        raise ValueError('Deuterium atom fraction must be in [0,1]')
    params['fuel'] = {k:v for k,v in {'D':fraction,'T':1.-fraction}.items() if v}
    dims = _numbers(opts.get('plasma_mesh','32 32'), int)
    if len(dims) != 2 or min(dims)<1:
        raise ValueError('Supply two positive R,Z mesh dimensions')
    params['mesh_resolution'] = tuple(dims)
    params['grid_density'] = int(opts.get('plasma_grid',150))
    if params['grid_density']<2:
        raise ValueError('Plasma cross-section integration grid must have at least two points per axis')
    plasma = generate(**params)
    rate = float(plasma.source.strength)
    if not math.isfinite(rate) or rate <= 0:
        raise ValueError('The plasma model produced no finite positive neutron emission rate')
    plasma.source.strength = 1.
    model.settings.source = plasma.source
    project_rate = float(cfg.get('neutronics',{}).get('sourceRate',0))
    effective = rate if opts.get('plasma_use_model_rate',True) else project_rate
    if not math.isfinite(effective) or effective < 0:
        raise ValueError('Invalid plasma normalization rate')
    cfg.setdefault('neutronics',{})['sourceRate']=effective
    info = dict(model='openmc-plasma-source 0.9.1 / NeSST 1.1.5', parameters=params, wheelSha256=PLASMA_WHEELS,
                profileDigest=_plasma_signature(opts), modelRatePerSecond=rate, effectiveRatePerSecond=effective,
                useModelRate=bool(opts.get('plasma_use_model_rate',True)),
                volumeM3=float(plasma.plasma_volume), fusionPowerMW=float(plasma.fusion_power),
                transportSourceStrength=float(plasma.source.strength), meshId=int(plasma.source.mesh.id),
                note='Thermal profile source discretized on the R,Z mesh. Transport samples one unit-normalized source neutron; multiply final tallies by the selected physical rate once.')
    write_json('plasma-source.json',info)


def read_plasma_normalization(folder, cfg):
    path=Path(folder)/'plasma-source.json'
    if not path.is_file():
        raise ValueError('缺少本次输运的等离子体源归一化记录')
    info=json.loads(path.read_text(encoding='utf-8'))
    opts=cfg.get('sourceResultTools') or {}
    if not isinstance(info,dict) or info.get('profileDigest') != _plasma_signature(opts):
        raise ValueError('等离子体源参数与本次输运记录不一致')
    rate=(info.get('modelRatePerSecond') if opts.get('plasma_use_model_rate',True)
          else cfg.get('neutronics',{}).get('sourceRate',0))
    if not isinstance(rate,(int,float)) or not math.isfinite(rate) or rate<0:
        raise ValueError('等离子体源强无效')
    info['effectiveRatePerSecond']=float(rate)
    return info


def _numbers(value, cast=float):
    parts = re.split(r'[,\s]+', value.strip()) if isinstance(value, str) else value
    return [cast(x) for x in parts if x != '']


def _input(value):
    if not value or not Path(value).is_file():
        raise ValueError(f'Input file missing: {value}')
    return Path(value).resolve()


def _bank_stats(path):
    with h5py.File(path, 'r') as f:
        if f.attrs.get('filetype') not in (b'source', b'statepoint') or 'source_bank' not in f:
            raise ValueError('Expected an OpenMC HDF5 source bank')
        data = f['source_bank']
        if not len(data):
            raise ValueError('Source bank contains no particles')
        count, weight, types, unit_weights = len(data), 0., set(), True
        for offset in range(0, count, 65536):
            block = data[offset:offset + 65536]
            weights = block['wgt']
            if not np.isfinite(weights).all() or (weights < 0).any():
                raise ValueError('Invalid source bank weights')
            weight += float(weights.sum(dtype=np.float64))
            unit_weights = unit_weights and bool(np.all(weights == 1.))
            types.update(int(p) for p in np.unique(block['particle']))
        if weight <= 0:
            raise ValueError('Zero source bank weight')
    return dict(count=count, totalWeight=weight, unitWeights=unit_weights,
                particles=[openmc.ParticleType(p).name for p in sorted(types)])


def _surface_settings(model, options):
    ids = _numbers(options.get('surfaces', ''), int)
    if not ids or len(set(ids)) != len(ids):
        raise ValueError('Select one or more distinct surface IDs')
    known = model.geometry.get_all_surfaces()
    if not any(isinstance(u, openmc.DAGMCUniverse) for u in model.geometry.get_all_universes().values()):
        missing = set(ids) - known.keys()
        if missing:
            raise ValueError(f'Surface IDs absent from generated geometry: {sorted(missing)}')
    result = dict(surface_ids=ids, max_particles=int(options.get('bankLimit', 1000000)),
                  max_source_files=1)
    direction = options.get('crossing', '')
    if direction:
        if direction not in ('cell', 'cellfrom', 'cellto'):
            raise ValueError('Invalid surface crossing sense')
        result[direction] = int(options['crossingCell'])
    model.settings.surf_source_write = result


def _track_settings(model, options):
    tracks = options.get('trackIds', '1 1 1')
    tracks = [_numbers(row, int) for row in re.split(r'[;\n]+', tracks) if row.strip()] if isinstance(tracks, str) else tracks
    if not tracks:
        raise ValueError('Supply at least one batch, generation, particle triple')
    for row in tracks:
        if len(row) != 3 or not (1 <= row[0] <= model.settings.batches
                and 1 <= row[1] <= (model.settings.generations_per_batch or 1)
                and 1 <= row[2] <= model.settings.particles):
            raise ValueError(f'Track identifier outside the configured run: {row}')
    model.settings.track = tracks
    model.settings.max_tracks = len(tracks)


def _collision_settings(model, options):
    if not hasattr(openmc.Settings, 'collision_track'):
        raise ValueError('Installed OpenMC lacks collision_track support')
    settings = dict(max_collisions=int(options.get('collisionLimit', 10000)), max_collision_track_files=1)
    for key, field in [('cell_ids', 'collisionCells'), ('reactions', 'collisionMT')]:
        ids = _numbers(options.get(field, ''), int)
        if ids:
            settings[key] = ids
    model.settings.collision_track = settings


def _configure_bias(model, opts):
    mode = opts.get('sourceBias', 'project')
    if mode == 'project':
        return
    if model.settings.run_mode != 'fixed source':
        raise ValueError('Source bias controls require a fixed-source run')
    if mode == 'uniform':
        if len(model.settings.source) < 2:
            raise ValueError('Uniform source-component sampling requires at least two project sources')
        if not hasattr(openmc.Settings, 'uniform_source_sampling'):
            raise ValueError('This kernel has no uniform source-component sampling API')
        model.settings.uniform_source_sampling = True
        return
    if mode != 'discreteEnergy':
        raise ValueError('Unknown source bias option')
    if not hasattr(openmc.stats.Discrete, 'bias'):
        raise ValueError('This OpenMC version has no native discrete energy bias API')
    index = int(opts.get('biasSourceIndex', '1')) - 1
    if not 0 <= index < len(model.settings.source):
        raise ValueError('Energy bias source index is out of range')
    source = model.settings.source[index]
    energy = getattr(source, 'energy', None)
    if not isinstance(energy, openmc.stats.Discrete):
        raise ValueError('Energy bias needs an independent source with a discrete energy distribution')
    q = np.array(_numbers(opts.get('biasProbabilities', '')))
    if (q.shape != np.shape(energy.p) or not np.isfinite(q).all() or np.any(q < 0)
            or not np.array_equal(q > 0, np.array(energy.p) > 0) or q.sum() <= 0):
        raise ValueError('Biased probabilities must have the same length and positive support as the physical energy probabilities')
    energy.bias = (q / q.sum()).tolist()


def configure_source_tools(model, cfg):
    opts = cfg.get('sourceResultTools') or {}
    mode = opts.get('sourceMode', 'project')
    if mode in ('bank', 'tokamak', 'plasmaMesh') and model.settings.run_mode != 'fixed source':
        raise ValueError('Source tools require fixed-source mode for source replacement')
    if mode == 'bank':
        path = _input(opts.get('bankPath'))
        stats = _bank_stats(path)
        strength = 1.
        if opts.get('applyBankFactor', True):
            sidecar = path.with_name(path.name + '.json')
            if not sidecar.is_file():
                raise ValueError('Parent-normalized replay requires the adjacent .h5.json metadata. For an external bank, select per-bank-entry normalization and supply its physical source rate.')
            meta = json.loads(_input(str(sidecar)).read_text(encoding='utf-8'))
            factor = meta.get('recordedEntriesPerParent')
            if meta.get('sha256') != digest(path) or factor is None or not math.isfinite(factor) or factor <= 0:
                raise ValueError('A matching complete fixed-source bank metadata file is required for parent normalization')
            if not stats['unitWeights'] and openmc.__version__.split('+',1)[0] != '0.15.3':
                raise ValueError('Weighted-bank parent normalization is verified for OpenMC 0.15.3 only')
            strength = factor
        model.settings.source = openmc.FileSource(opts['bankPath'], strength=strength)
        if 'photon' in stats['particles']:
            model.settings.photon_transport = True
    elif mode == 'plasmaMesh':
        _plasma_model(model,cfg,opts)
    elif mode == 'tokamak':
        if not hasattr(openmc, 'TokamakSource'):
            raise ValueError('TokamakSource is unavailable in OpenMC ' + openmc.__version__)
        params = {key: float(opts[key]) for key in ('major_radius','minor_radius','elongation','triangularity',
                   'shafranov_shift','vertical_shift','phi_start','phi_extent') if key in opts}
        for key in ('r_over_a', 'emission_density'):
            params[key] = _numbers(opts[key])
        params['energy'] = openmc.stats.Discrete([float(opts['tokamakEnergy'])], [1.])
        model.settings.source = openmc.TokamakSource(**params)
    elif mode != 'project':
        raise ValueError('Unknown source selection: ' + str(mode))
    _configure_bias(model, opts)
    if opts.get('record'):
        _surface_settings(model, opts)
    if opts.get('tracks'):
        _track_settings(model, opts)
    if opts.get('collisions'):
        _collision_settings(model, opts)


def finalize_source_record(model, cfg, statepoint):
    """Write a sibling metadata file only for the dedicated one-file recording policy."""
    options = cfg.get('sourceResultTools') or {}
    if not options.get('record'):
        return None
    folder = Path(statepoint).resolve().parent
    banks = sorted(folder.glob('surface_source*.h5'))
    if not banks:
        return dict(kind='surface', files=[], note='No surface crossing bank was produced')
    with openmc.StatePoint(statepoint, autolink=False) as state:
        fixed = model.settings.run_mode == 'fixed source'
        histories = int(state.n_particles) * int(state.current_batch) if fixed else None
        final_batch = int(state.current_batch) == model.settings.batches
    settings = model.settings.surf_source_write
    reports = []
    for path in banks:
        stats = _bank_stats(path)
        # OpenMC FileSource samples entries uniformly and preserves their site weights.
        # Keep this distinction from the physical weighted crossing current.
        single = len(banks) == 1 and int(cfg.get('neutronics', {}).get('mpiRanks', 1)) == 1
        fresh = not cfg.get('sourceRecordRestart', False)
        complete = single and fresh and fixed and final_batch and stats['count'] < settings['max_particles']
        total_strength = sum(s.strength for s in model.settings.source)
        meta = dict(**stats, kind='surface', file=path.name, sha256=digest(path),
                    historyCount=histories, surfaceSettings=settings, parentSourceStrength=total_strength,
                    recordedEntriesPerParent=(total_strength * stats['count'] / histories if complete else None),
                    weightedCrossingsPerParent=(total_strength * stats['totalWeight'] / histories if complete else None),
                    parentRatePerSecond=cfg.get('neutronics', {}).get('sourceRate', 0),
                    note='FileSource retains original site weights. Parent-normalized replay uses the entry-count factor once, then the original physical parent rate. An incomplete, capped, restarted or multi-rank bank needs independent normalization. Replay standard errors are conditional on this finite bank.')
        write_json(path.with_name(path.name + '.json'), meta)
        reports.append(meta)
    return dict(kind='surface', banks=reports, files=[p.name for p in banks])


def _scalar(value):
    if isinstance(value, np.generic):
        value = value.item()
    if isinstance(value, bytes):
        return value.decode(errors='replace')
    if isinstance(value, float) and not math.isfinite(value):
        return None
    return value


def _row(state):
    row = {}
    for key in state.dtype.names:
        field = state[key]
        if key in ('r', 'u'):
            for i, axis in enumerate('xyz'):
                row[key + axis] = float(field[i])
        else:
            row[key] = _scalar(field)
    if 'particle' in row:
        row['particle'] = openmc.ParticleType(row['particle']).name
    return row


def _sample_rows(path):
    with h5py.File(path, 'r') as f:
        kind = _scalar(f.attrs.get('filetype', ''))
        if kind == 'track':
            for name in sorted(f):
                track = openmc.Track(f[name])
                for idx, branch in enumerate(track.particle_tracks):
                    for state in branch.states:
                        yield dict(history=name, branch=idx, particle=branch.particle.name, **_row(state))
            return
        dataset = {'source': 'source_bank', 'statepoint': 'source_bank',
                   'collision_track': 'collision_track_bank'}.get(kind)
        if not dataset or dataset not in f:
            raise ValueError('Expected source_bank, collision_track_bank, or an OpenMC track file')
        data = f[dataset]
        for i in range(0, len(data), 65536):
            for state in data[i:i + 65536]:
                yield _row(state)


def inspect_particles(path):
    with h5py.File(path, 'r') as f:
        kind = _scalar(f.attrs.get('filetype', ''))
    preview = []
    total = 0
    filename = 'particle-records.csv'
    with Path(filename).open('w', newline='', encoding='utf-8-sig') as stream:
        writer = None
        for row in _sample_rows(path):
            if writer is None:
                writer = csv.DictWriter(stream, fieldnames=list(row))
                writer.writeheader()
            writer.writerow(row)
            if len(preview) < 2000:
                preview.append(row)
            total += 1
    report = dict(kind=kind, input=str(path), rows=preview, count=total, previewLimit=2000, files=[filename],
                  units=dict(r='cm', u='direction cosine', E='eV', dE='eV', time='s'))
    sidecar = path.with_name(path.name + '.json')
    if sidecar.is_file() and kind == 'source':
        metadata = json.loads(sidecar.read_text(encoding='utf-8'))
        if metadata.get('sha256') == digest(path):
            report['normalization'] = metadata
    return report


def _bin_label(filt, index):
    try:
        entry = filt.bins[index]
        return str(entry.tolist() if isinstance(entry, np.ndarray) else _scalar(entry))
    except (AttributeError, IndexError, TypeError):
        return f'bin {index}'


def mesh_catalog(path):
    with openmc.StatePoint(path, autolink=False) as state:
        tallies = []
        for t in state.tallies.values():
            if sum(type(f) is openmc.MeshFilter for f in t.filters) != 1:
                continue
            filters = []
            for f in t.filters:
                if type(f) is not openmc.MeshFilter:
                    filters.append(dict(id=int(f.id), type=f.short_name, count=f.num_bins,
                                        labels=[_bin_label(f,i) for i in range(min(f.num_bins, 256))]))
            tallies.append(dict(id=int(t.id), name=t.name, filters=filters, scores=t.scores, nuclides=t.nuclides))
    return dict(kind='mesh-info', input=str(path), tallies=tallies)


def _write_mesh_vtk(path, mesh_filter, data):
    mesh = mesh_filter.mesh
    shift = mesh_filter.translation
    rotation = getattr(mesh_filter, 'rotation', None)
    if rotation is not None and np.any(rotation):
        raise ValueError('VTK export of a rotated mesh filter is unavailable')
    if isinstance(mesh, (openmc.RegularMesh, openmc.RectilinearMesh)):
        if mesh.n_dimension != 3:
            raise ValueError('VTK volume export requires a three-dimensional mesh')
        if isinstance(mesh, openmc.RegularMesh):
            axes = [np.linspace(a,b,n+1) for a,b,n in zip(mesh.lower_left, mesh.upper_right, mesh.dimension)]
        else:
            axes = [mesh.x_grid, mesh.y_grid, mesh.z_grid]
        axes = [axis + (shift[i] if shift is not None else 0) for i,axis in enumerate(axes)]
        with path.open('w', encoding='ascii') as stream:
            stream.write('# vtk DataFile Version 3.0\nOpenMC native tally per source\nASCII\nDATASET RECTILINEAR_GRID\n')
            stream.write('DIMENSIONS ' + ' '.join(str(len(x)) for x in axes) + '\n')
            for name, axis in zip('XYZ', axes):
                stream.write(f'{name}_COORDINATES {len(axis)} double\n')
                np.savetxt(stream, axis, fmt='%.17g')
            stream.write(f'CELL_DATA {math.prod(len(x)-1 for x in axes)}\n')
            for name, values in data.items():
                stream.write(f'SCALARS {name} double 1\nLOOKUP_TABLE default\n')
                np.savetxt(stream, values, fmt='%.17g')
    else:
        if shift is not None and np.any(shift):
            raise ValueError('VTK export of translated non-Cartesian mesh filters is unavailable')
        mesh.write_data_to_vtk(str(path), datasets=data, volume_normalization=False)


def export_mesh(path, opts):
    with openmc.StatePoint(path, autolink=False) as state:
        tally = state.get_tally(id=int(opts['tallyId']))
        meshes = [f for f in tally.filters if type(f) is openmc.MeshFilter]
        if len(meshes) != 1:
            raise ValueError('Select a tally containing exactly one spatial MeshFilter')
        other = [f for f in tally.filters if f is not meshes[0]]
        indices = _numbers(opts.get('filterBins', ''), int)
        if len(indices) != len(other):
            raise ValueError(f'Supply {len(other)} zero-based non-mesh bin indices in filter order')
        selected = {}
        for filt, index in zip(other, indices):
            if not 0 <= index < filt.num_bins:
                raise ValueError(f'{filt.short_name} index {index} is outside 0 .. {filt.num_bins-1}')
            selected[int(filt.id)] = index
        score = str(opts.get('score') or tally.scores[0])
        nuc = str(opts.get('nuclide') or tally.nuclides[0])
        selector = tuple(selected.get(int(f.id), slice(None)) for f in tally.filters) + (
                    tally.get_nuclide_index(nuc), tally.get_score_index(score))
        datasets = {field: tally.get_reshaped_data(value=field)[selector].reshape(-1) for field in ('mean','std_dev')}
        name = f'tally-{tally.id}-slice.vtk'
        _write_mesh_vtk(Path(name), meshes[0], datasets)
        return dict(kind='mesh-vtk', input=str(path), tally=int(tally.id), score=score, nuclide=nuc,
                    selection=[dict(filter=int(f.id), type=f.short_name, index=i, bin=_bin_label(f,i)) for f,i in zip(other,indices)],
                    mesh=int(meshes[0].mesh.id), cells=datasets['mean'].size, files=[name],
                    values='OpenMC native bin means and standard errors; no volume normalization')


def virtual_response(path, opts, cfg):
    from tally_support import material_from_config, project_materials
    materials = [m for m in cfg.get('materials', []) if int(m['id']) == int(opts['materialId'])]
    if not materials:
        raise ValueError('Virtual material ID is missing from this project')
    if materials[0].get('mixture'):
        mat = next(m for m in project_materials(cfg['materials'], openmc) if m.id == materials[0]['id'])
    else:
        mat = material_from_config(materials[0], openmc)
    densities = mat.get_nuclide_atom_densities()
    with openmc.StatePoint(path, autolink=False) as state:
        t = state.get_tally(id=int(opts['tallyId']))
        if t.multiply_density or 'total' in t.nuclides or not t.nuclides:
            raise ValueError('Virtual response requires a microscopic tally with multiply_density=false and individual nuclides')
        if not any(n in densities for n in t.nuclides):
            raise ValueError('Selected material and tally have no common nuclides')
        if hasattr(t, 'apply_virtual_material'):
            t.apply_virtual_material(mat)
            means, deviations = t.mean, t.std_dev
            method = 'OpenMC Tally.apply_virtual_material'
        else:
            factors = np.array([densities.get(n,0.) for n in t.nuclides])[None,:,None]
            means, deviations = t.mean*factors, t.std_dev*factors
            method = 'density scaling of microscopic nuclide means and standard errors'
        if not np.isfinite(means).all():
            raise ValueError('Nonfinite virtual-material tally mean')
        name = 'virtual-material.csv'
        with Path(name).open('w', newline='', encoding='utf-8-sig') as stream:
            w = csv.writer(stream)
            w.writerow(['filterBin', 'nuclide', 'score', 'density_atom_b_cm','mean','std_dev'])
            for i, j, k in np.ndindex(means.shape):
                w.writerow([i,t.nuclides[j],t.scores[k],densities.get(t.nuclides[j],0.),means[i,j,k],deviations[i,j,k]])
        return dict(kind='virtual', input=str(path), material=int(mat.id), tally=int(t.id), method=method,
                    count=int(means.size), files=[name], filters=[dict(id=int(f.id), type=f.short_name, bins=f.num_bins) for f in t.filters],
                    note='Values retain each nuclide and filter bin; standard errors apply to individual contributions.')


def _filter_signature(filt):
    """Compare serialized physical definitions, allowing IDs to change between jobs."""
    from lxml import etree
    node = filt.to_xml_element()
    node.attrib.pop('id', None)
    mesh = getattr(filt, 'mesh', None)
    if mesh is not None:
        # The kernel statepoint does not guarantee identity of external mesh files.
        if isinstance(mesh, openmc.UnstructuredMesh):
            raise ValueError('无法仅凭两个 Statepoint 核验非结构网格的单元对应关系')
        definition = mesh.to_xml_element()
        for key in ('id','name'):
            definition.attrib.pop(key, None)
        if node.find('bins') is not None:
            node.find('bins').text = 'mesh'
        if 'mesh' in node.attrib:
            node.set('mesh','mesh')
        node.append(definition)
    return etree.tostring(node, method='c14n')


def _nuclides(data, ident):
    return [_scalar(n).strip() for n in data[f'tallies/tally {ident}/nuclides'][()]]


def _compatible_tallies(a, b, raw):
    if a.multiply_density != b.multiply_density:
        raise ValueError('两项 Tally 使用的核素原子密度约定不同')
    if a.derivative is not None or b.derivative is not None:
        raise ValueError('微扰导数 Tally 暂不支持效率比较')
    if [_filter_signature(f) for f in a.filters] != [_filter_signature(f) for f in b.filters]:
        raise ValueError('两项 Tally 的过滤器顺序、几何、分箱边界或响应函数不同')
    scores = [s for s in a.scores if s in b.scores]
    trial_nuclides = set(_nuclides(raw[1], b.id))
    nuclides = [n for n in _nuclides(raw[0], a.id) if n in trial_nuclides]
    if not scores or not nuclides:
        raise ValueError('两个 Tally 没有共同的计分或核素')
    return scores, nuclides


def _efficiency_catalog(base, trial, raw):
    choices, excluded = [], []
    for key in sorted(base.tallies.keys() & trial.tallies.keys()):
        a, b = base.tallies[key], trial.tallies[key]
        try:
            scores, nuclides = _compatible_tallies(a,b,raw)
        except ValueError as exc:
            excluded.append(dict(id=int(key),reason=str(exc)))
            continue
        filters = [dict(id=int(f.id), type=f.short_name, count=int(f.num_bins),
                        labels=[_bin_label(f,i) for i in range(min(f.num_bins,256))]) for f in a.filters]
        choices.append(dict(id=int(key), name=a.name, scores=scores, nuclides=nuclides, filters=filters))
    return dict(kind='efficiency-info', tallies=choices, excluded=excluded)


def _score_unit(tally, score):
    if any(isinstance(f,openmc.EnergyFunctionFilter) for f in tally.filters):
        return 'OpenMC 响应函数加权计分 / 源粒子'
    if score == 'flux':
        return '粒子·cm / 源粒子'
    if score == 'current':
        return '粒子 / 源粒子'
    if score in ('heating','heating-local','damage-energy','kappa-fission','fission-q-recoverable'):
        return 'eV / 源粒子' if tally.multiply_density else 'eV·b·cm / (原子·源粒子)'
    if score in ('total','absorption','fission','scatter','capture') or score.startswith('(') or score.isdigit():
        return '反应数 / 源粒子' if tally.multiply_density else 'b·cm / 源粒子'
    return 'OpenMC 原生计分 / 源粒子'


def _efficiency_row(state, raw, tally, indices, score, nuc, clock):
    # Read just the selected bin's raw batch moments, including on older files
    # where OpenMC's whole-array loader requires an absent simulation timer.
    flat = 0
    for f, index in zip(tally.filters, indices):
        flat = flat * f.num_bins + index
    item = _nuclides(raw, tally.id).index(nuc) * len(tally.scores) + tally.scores.index(score)
    group = raw[f'tallies/tally {tally.id}']
    accumulated, squared = (float(v) for v in group['results'][flat,item,:2])
    n = int(group['n_realizations'][()])
    mean = accumulated/n if n else math.nan
    std = math.nan
    if n >= 2:
        variance_term = squared/n - mean*mean
        if variance_term >= 0:
            std = math.sqrt(variance_term / (n-1))
        elif math.isclose(squared/n, mean*mean, rel_tol=1e-14):
            std = 0.
    runtime = float(raw[f'runtime/{clock}'][()]) if f'runtime/{clock}' in raw else math.nan
    re, fom, issue = None, None, []
    if n < 2:
        issue.append('有效批次数不足 2')
    elif not math.isfinite(mean) or mean == 0:
        issue.append('均值为零或无效')
    elif not math.isfinite(std) or std < 0:
        issue.append('标准误差无效')
    else:
        re = abs(std / mean)
        if not math.isfinite(re):
            issue.append('相对误差超出数值范围')
            re = None
        elif re == 0:
            issue.append('标准误差为零，无法估计效率')
    if not math.isfinite(runtime) or runtime <= 0:
        issue.append('所选计时缺失或非正')
    if not issue:
        denom = re * re * runtime
        if denom > 0 and math.isfinite(denom) and math.isfinite(1. / denom):
            fom = 1. / denom
        else:
            issue.append('FOM 超出数值范围')
    return dict(mean=_scalar(mean), standardError=_scalar(std), relativeError=re,
                seconds=_scalar(runtime), fomPerSecond=fom, status='，'.join(issue) or '有效',
                estimator=tally.estimator, realizations=n, seed=int(state.seed),
                particlesPerBatch=int(state.n_particles),currentBatch=int(state.current_batch))


def _run_context(path):
    snapshot = path.parent/'project.json'
    if not snapshot.is_file():
        return {}
    try:
        return json.loads(snapshot.read_text(encoding='utf-8-sig'))
    except (OSError, ValueError):
        return {}


def compare_efficiency(opts, catalog_only=False):
    paths = [_input(opts.get(k)) for k in ('referenceStatepoint','candidateStatepoint')]
    with (openmc.StatePoint(paths[0], autolink=False) as base, openmc.StatePoint(paths[1],autolink=False) as trial,
          h5py.File(paths[0],'r') as first, h5py.File(paths[1],'r') as second):
        raw = (first, second)
        modes = [_scalar(h5['energy_mode'][()]) if 'energy_mode' in h5 else None for h5 in raw]
        if base.run_mode != trial.run_mode or modes[0] != modes[1]:
            raise ValueError('两份 Statepoint 的输运模式或能量模式不同')
        if catalog_only:
            return _efficiency_catalog(base, trial, raw)
        ident = int(opts['efficiencyTallyId'])
        if ident not in base.tallies or ident not in trial.tallies:
            raise ValueError('所选 Tally ID 未同时出现在两份 Statepoint 中')
        tallies = [state.tallies[ident] for state in (base,trial)]
        scores, nuclides = _compatible_tallies(*tallies, raw)
        score, nuc = opts.get('efficiencyScore') or scores[0], opts.get('efficiencyNuclide') or nuclides[0]
        if score not in scores or nuc not in nuclides:
            raise ValueError('所选 Score 或核素不同时存在于两个 Tally')
        indices = _numbers(opts.get('efficiencyBins',''),int)
        filters = tallies[0].filters
        if len(indices) != len(filters) or any(not 0 <= i < f.num_bins for f,i in zip(filters,indices)):
            raise ValueError('需为每个过滤器指定有效的分箱序号（从 0 起）')
        clock = opts.get('efficiencyClock','simulation')
        if clock not in ('simulation','transport'):
            raise ValueError('效率比较计时可选择 simulation 或 transport')
        rows = [_efficiency_row(s,h,t,indices,score,nuc,clock) for s,h,t in zip((base,trial),raw,tallies)]
        for row,path in zip(rows,paths):
            row['statepoint'] = str(path)
        contexts = [_run_context(p) for p in paths]
        for row,cfg in zip(rows,contexts):
            variance = (cfg.get('neutronics',{}).get('variance') or {}).get('mode')
            row['varianceSetting'] = variance or 'unknown'
        shared = []
        if paths[0].samefile(paths[1]):
            shared.append('同一文件，结果完全相关')
        elif paths[0].parent == paths[1].parent:
            shared.append('来自同一运行目录，批次可能重叠')
        if base.seed == trial.seed:
            shared.append('随机种子相同，历史可能相关')
        bank_paths=[c.get('sourceResultTools',{}).get('bankPath') if c.get('sourceResultTools',{}).get('sourceMode')=='bank' else None for c in contexts]
        if bank_paths[0] and bank_paths[0] == bank_paths[1]:
            shared.append('两组复用了同一有限粒子库')
        input_checks = {}
        for name in ('geometry.xml', 'materials.xml'):
            files = [p.parent/name for p in paths]
            input_checks[name] = ('相同' if digest(files[0]) == digest(files[1]) else '内容不同') if all(f.is_file() for f in files) else '缺少可核对的 XML'
        unit=_score_unit(tallies[0],score)
        a,b=[r['fomPerSecond'] for r in rows]
        ratio = b/a if a and b else None
        return dict(kind='efficiency',tally=ident,score=score,nuclide=nuc,
                    selection=[dict(filter=f.short_name,index=i,bin=_bin_label(f,i)) for f,i in zip(filters,indices)],
                    scoreUnit=unit,clock=clock,timeUnit='s',fomUnit='1/s',fomDefinition='1 / (relativeError² × seconds)',
                    reference=rows[0],candidate=rows[1],candidateOverReference=_scalar(ratio),
                    correlation='；'.join(shared) if shared else '种子不同；独立性和共同上游历史需结合输入确认',
                    inputFiles=input_checks,
                    note='比较使用 Statepoint 原始计分和所选阶段的墙钟时间。权窗预生成成本、处理器配置与源强约定需结合各运行输入核对。')


def run_source_result_task(task, model, cfg, threads):
    opts = cfg.get('sourceResultTools') or {}
    if task == 'source-capabilities':
        report = dict(kind='capabilities', openmc=openmc.__version__, tokamak=hasattr(openmc,'TokamakSource'),
                      externalPlasmaSourceInstalled=importlib.util.find_spec('openmc_plasma_source') is not None,
                      bundledPlasmaWheels=all((Path(__file__).resolve().parent/'plasma_deps'/n).is_file() for n in PLASMA_WHEELS),
                      virtualMaterialNative=hasattr(openmc.Tally,'apply_virtual_material'),
                      virtualMaterialPostprocess=hasattr(openmc.Tally,'multiply_density'),
                      uniformSourceSampling=hasattr(openmc.Settings, 'uniform_source_sampling'),
                      discreteEnergyBias=hasattr(openmc.stats.Discrete, 'bias'),
                      collisionTracking=hasattr(openmc.Settings,'collision_track'))
        try:
            _plasma_backend()
            report['plasmaMeshReady'] = True
        except (ImportError, ValueError, OSError) as exc:
            report.update(plasmaMeshReady=False,plasmaMeshDiagnostic=str(exc))
    elif task in ('source-record', 'source-tracks'):
        if task == 'source-record':
            _surface_settings(model, opts)
        elif not opts.get('collisions') or opts.get('tracks'):
            _track_settings(model, opts)
        if task == 'source-tracks' and opts.get('collisions'):
            _collision_settings(model, opts)
        model.export_to_xml()
        model.export_to_model_xml()
        statepoint = run_subprocess(model, cfg, SimpleNamespace(threads=threads, restart=None, debug=False))
        if task == 'source-record':
            effective_cfg = dict(cfg, sourceResultTools=dict(opts, record=True))
            report = finalize_source_record(model,effective_cfg,statepoint)
            if not report['files']:
                raise ValueError(report['note'])
        else:
            files = sorted(p.name for wildcard in ('tracks*.h5','collision_track*.h5') for p in Path(statepoint).parent.glob(wildcard))
            if not files:
                raise ValueError('No track or collision file was produced')
            report = dict(kind='recorded-tracks',files=files)
        report['statepoint'] = str(statepoint)
    elif task in ('source-efficiency-info', 'source-efficiency'):
        report = compare_efficiency(opts, catalog_only=task.endswith('-info'))
    else:
        path = _input(opts.get('resultPath'))
        if task == 'source-inspect':
            report = inspect_particles(path)
        elif task == 'source-mesh-info':
            report = mesh_catalog(path)
        elif task == 'source-mesh-vtk':
            report = export_mesh(path, opts)
        elif task == 'source-virtual':
            report = virtual_response(path, opts, cfg)
        else:
            raise ValueError('Unknown source/result task: ' + task)
    write_json('source-results.json', report)
    return report
