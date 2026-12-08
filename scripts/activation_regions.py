"""Resolve activation domains in the coordinates and instance order used by OpenMC."""
import math
from pathlib import Path

import numpy as np
import openmc
import openmc.lib


def world_bounds(bounds, rotation, translation):
    lo, hi = np.asarray(bounds, dtype=float)
    low, high = translation.copy(), translation.copy()
    for output, row in enumerate(rotation):
        for axis, coefficient in enumerate(row):
            if coefficient:
                a, b = coefficient * lo[axis], coefficient * hi[axis]
                low[output] += min(a, b)
                high[output] += max(a, b)
    return low, high


def _path_box(path, cells, lattices, mesh_bounds):
    rotation, shift = np.eye(3), np.zeros(3)
    low, high = np.full(3, -np.inf), np.full(3, np.inf)
    for token in path.split('->'):
        if token.startswith('u'):
            continue
        if token.startswith('l'):
            number, indices = token[1:].split('(')
            lattice = lattices[int(number)]
            index = tuple(map(int, indices.rstrip(')').split(',')))
            center = -np.array(lattice.get_local_coordinates((0., 0., 0.), index))
            shift += rotation @ center
            half = np.full(3, np.inf)
            if isinstance(lattice, openmc.RectLattice):
                half[:lattice.ndim] = np.array(lattice.pitch) / 2
            else:
                # A regular hexagon fits in the square of its circumradius.
                half[:2] = lattice.pitch[0] / math.sqrt(3)
                if lattice.num_axial is not None:
                    half[2] = lattice.pitch[1] / 2
            a, b = world_bounds((-half, half), rotation, shift)
        else:
            cell = cells[int(token[1:])]
            bounds = mesh_bounds.get(cell.id)
            if bounds is None:
                bounds = cell.bounding_box
                if callable(bounds):
                    bounds = bounds()
            a, b = world_bounds(bounds, rotation, shift)
            if cell.translation is not None:
                shift += rotation @ cell.translation
            if cell.rotation is not None:
                rotation = rotation @ np.linalg.inv(cell.rotation_matrix)
        low, high = np.maximum(low, a), np.minimum(high, b)
    return low, high


def activation_regions(model, cfg, selections, need_sources=True, measure=False):
    """Select only material-bearing physical instances under the requested cells."""
    geometry = model.geometry
    cells = geometry.get_all_cells()
    mesh_bounds = getattr(model, '_studio_dagmc_bounds', {})
    dag = [u for u in geometry.get_all_universes().values() if isinstance(u, openmc.DAGMCUniverse)]
    if dag and not mesh_bounds:
        from solver_tasks import _geometry_only_windows, _resolve_runtime_files
        _resolve_runtime_files(model)
        # Material assignments and local volume bounds come from the native mesh.
        with _geometry_only_windows(model), openmc.lib.TemporarySession(model, output=False):
            model.sync_dagmc_universes()
            for u in dag:
                for cid in u.cells:
                    mesh_bounds[cid] = openmc.lib.cells[cid].bounding_box
        model._studio_dagmc_bounds = mesh_bounds
        cells = geometry.get_all_cells()
    geometry.determine_paths()
    roots = {}
    requests = []
    for row in selections:
        cid, instance = int(row['cell']), int(row.get('instance', -1))
        if cid not in cells:
            raise ValueError(f'当前几何中找不到活化栅元 {cid}')
        paths = cells[cid].paths
        if instance < -1 or instance >= len(paths):
            raise ValueError(f'栅元 {cid} 不存在实例 {instance}')
        volume = float(row.get('volume') or 0.)
        if volume < 0 or not math.isfinite(volume):
            raise ValueError(f'栅元 {cid} 的体积无效')
        if volume and instance == -1 and len(paths) > 1:
            raise ValueError(f'逐实例体积请指定栅元 {cid} 的实例号')
        selected_paths = paths if instance == -1 else [paths[instance]]
        requests.append((cid, instance, selected_paths))
        for path in selected_paths:
            if roots.get(path) and volume and roots[path] != volume:
                raise ValueError(f'同一实例的有效体积输入冲突：{path}')
            roots[path] = volume or roots.get(path, 0.)
    if not roots:
        raise ValueError('请选择至少一个活化栅元')
    opts = cfg.get('neutronics', {})
    manual = cfg.get('geometryTasks', {}).get('volume', {})
    lattices = geometry.get_all_lattices()
    selected = []
    covered = set()
    for cell in cells.values():
        if cell.fill_type not in ('material', 'distribmat'):
            continue
        boxes = {}
        rows = []
        for idx, path in enumerate(cell.paths):
            prefixes = path.split('->')
            matched = [p for i in range(1, len(prefixes)+1) if (p := '->'.join(prefixes[:i])) in roots]
            material = cell.fill[idx] if cell.fill_type == 'distribmat' else cell.fill
            if not matched or material is None:
                continue
            covered.update(matched)
            key = f'{cell.id}:{idx}'
            volume = roots.get(path) or opts.get('instanceVolumes', {}).get(key)
            sigma = opts.get('instanceVolumeStdCm3', {}).get(key)
            if not volume and cell.num_instances == 1:
                volume = opts.get('cellVolumes', {}).get(str(cell.id)) or cell.volume
                sigma = opts.get('cellVolumeStdCm3', {}).get(str(cell.id))
            if volume is not None and (not math.isfinite(volume) or volume <= 0):
                raise ValueError(f'实例 {path} 的有效体积须为正')
            record = dict(cell=int(cell.id), instance=idx, path=path, materialId=int(material.id))
            if volume:
                record.update(volumeCm3=volume, volumeSource='given')
                if sigma is not None:
                    record['volumeStdCm3'] = sigma
            rows.append(record)
        if not rows:
            continue
        if need_sources or any('volumeCm3' not in r for r in rows):
            for idx, path in enumerate(cell.paths):
                lo, hi = _path_box(path, cells, lattices, mesh_bounds)
                if not np.isfinite([lo, hi]).all() and manual.get('autoBounds') is False:
                    from geometry_tasks import _bounds
                    a, b = _bounds(geometry, manual)
                    lo, hi = np.maximum(lo, a), np.minimum(hi, b)
                boxes[idx] = lo, hi
            for row in rows:
                idx = row['instance']
                lo, hi = boxes[idx]
                if not np.isfinite([lo, hi]).all():
                    raise ValueError(f"{row['path']} 无法推导有限的全局范围，请在几何随机体积页面指定覆盖整个活化域的范围（cm）")
                if np.any(hi <= lo):
                    raise ValueError(f"{row['path']} 经父级裁切后没有正体积")
                row.update(lower=lo.tolist(), upper=hi.tolist())
                row['instanceConstraint'] = any(i != idx and np.all(np.minimum(hi,b)>np.maximum(lo,a))
                                                for i,(a,b) in boxes.items())
        selected.extend(rows)
    for cid, instance, paths in requests:
        if covered.isdisjoint(paths):
            suffix = f' 实例 {instance}' if instance >= 0 else ''
            raise ValueError(f'栅元 {cid}{suffix} 中没有可活化的材料')
    if measure:
        missing = [r for r in selected if 'volumeCm3' not in r]
        if missing:
            samples = int(manual.get('samples') or cfg.get('solverTasks', {}).get('volumeSamples') or 100000)
            _measure_regions(model, missing, samples)
    return sorted(selected, key=lambda r:(r['cell'], r['instance']))


def _measure_regions(model, regions, samples):
    from runtime_support import status
    from solver_tasks import _geometry_only_windows
    if samples <= 0:
        raise ValueError('随机体积采样数须为正')
    rng = np.random.default_rng(model.settings.seed or 1)
    with _geometry_only_windows(model), openmc.lib.TemporarySession(model, output=False):
        for i, r in enumerate(regions):
            status('instance_volumes', phase=f"测量 {r['path']} 的有效体积", completed=i, total=len(regions))
            hits = 0
            for start in range(0, samples, 4096):
                for point in rng.uniform(r['lower'], r['upper'], (min(samples-start,4096),3)):
                    try:
                        cell, index = openmc.lib.find_cell(point)
                    except openmc.exceptions.GeometryError:
                        continue
                    hits += cell.id == r['cell'] and index == r['instance']
            if not hits:
                raise ValueError(f"{r['path']} 的 {samples} 个采样点均未命中，请增加采样或填写已知有效体积")
            fraction = hits / samples
            box = float(np.prod(np.subtract(r['upper'],r['lower'])))
            z = 1.959963984540054
            denom = 1 + z*z/samples
            center = (fraction + z*z/(2*samples))/denom
            delta = z*math.sqrt(fraction*(1-fraction)/samples + z*z/(4*samples*samples))/denom
            r.update(volumeCm3=box*fraction, volumeStdCm3=box*math.sqrt(fraction*(1-fraction)/samples),
                     volume95Cm3=[box*max(0.,center-delta),box*min(1.,center+delta)],
                     volumeSource='sampled', hits=hits, samples=samples)


def photon_sources(regions, materials, cells, folder, cache):
    """Return normalized sources and unnormalized physical rates per instance."""
    from lxml import etree
    folder = Path(folder).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    strengths, planned = [], []
    for r, material in zip(regions, materials, strict=True):
        energy = material.get_decay_photon_energy()
        rate = float(energy.integral()) if energy is not None else 0.
        strengths.append(dict(cell=r['cell'], cellId=r['cell'], instance=r['instance'],
                              path=r['path'], photonsPerSecond=rate))
        if rate > 0:
            planned.append((r, energy, rate))
    total = sum(rate for _, _, rate in planned)
    sources = []
    for r, energy, rate in planned:
        source = openmc.IndependentSource(space=openmc.stats.Box(r['lower'],r['upper']),
            energy=energy,particle='photon',strength=rate/total,constraints={'domains':[cells[r['cell']]]})
        if r.get('instanceConstraint'):
            library = instance_library(cache)
            params = folder / f"source-{r['cell']}-{r['instance']}.xml"
            node = source.to_xml_element()
            node.set('cell',str(r['cell']))
            node.set('instance',str(r['instance']))
            etree.ElementTree(node).write(str(params), encoding='utf-8')
            source = openmc.CompiledSource(library=library, parameters=str(params), strength=rate/total)
        sources.append(source)
    return sources, strengths, total


def instance_library(cache):
    """Build once per run against the same OpenMC installation as the driver."""
    import os
    import subprocess
    import sys
    import shutil
    import hashlib
    src = Path(__file__).with_name('r2s_instance_source.cpp')
    runtime = Path(openmc.lib._dll._name).resolve()
    stamp = f'{runtime}:{runtime.stat().st_mtime_ns}:{runtime.stat().st_size}'.encode()
    key = hashlib.sha256(src.read_bytes()+stamp).hexdigest()[:16]
    base = Path(cache).resolve() / 'instance-source' / key
    base.mkdir(parents=True, exist_ok=True)
    suffix = '.dll' if os.name=='nt' else ('.dylib' if sys.platform=='darwin' else '.so')
    lib = base / ('studio_instance' + suffix)
    if lib.exists():
        return lib
    shutil.copyfile(src, base/src.name)
    (base/'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.15)\nproject(InstanceSource LANGUAGES C CXX)\n'
        'find_package(OpenMC CONFIG REQUIRED)\nadd_library(studio_instance SHARED r2s_instance_source.cpp)\n'
        'target_compile_features(studio_instance PRIVATE cxx_std_17)\n'
        'target_link_libraries(studio_instance PRIVATE OpenMC::libopenmc pugixml::pugixml)\n'
        'set_target_properties(studio_instance PROPERTIES PREFIX "" WINDOWS_EXPORT_ALL_SYMBOLS ON)\n', encoding='utf-8')
    prefix = Path(sys.prefix)
    env = dict(os.environ, PATH=str(prefix/'bin')+os.pathsep+os.environ.get('PATH',''))
    for cmd in (['cmake','-S',str(base),'-B',str(base/'build'),'-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_PREFIX_PATH='+str(prefix)], ['cmake','--build',str(base/'build'),'--config','Release']):
        proc = subprocess.run(cmd, env=env, text=True, capture_output=True)
        if proc.returncode:
            raise RuntimeError('编译 OpenMC 实例源失败：'+proc.stdout[-1500:]+proc.stderr[-2200:])
    built = next((base/'build').rglob(lib.name))
    shutil.copyfile(built, lib)
    return lib
