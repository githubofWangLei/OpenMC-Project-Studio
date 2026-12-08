"""OpenMC solver tasks launched from the Studio. Input lengths are cm, energies eV."""
import copy
import csv
import itertools
import json
import math
import os
import re
import shutil
from contextlib import contextmanager
from pathlib import Path
from tempfile import NamedTemporaryFile, TemporaryDirectory
from types import SimpleNamespace

from neutronics import digest, dose_step_indices, finite_positive, schedule, transport_variance
from runtime_support import run_subprocess, status, write_json

EV_J = 1.602176634e-19


def _path(value):
    raw = str(value or '').replace(chr(92), '/')
    if os.name == 'posix' and re.match(r'^[A-Za-z]:/', raw):
        raw = '/mnt/' + raw[0].lower() + raw[2:]
    if os.name == 'posix' and re.match(r'^//(?:wsl\$|wsl\.localhost)/', raw, re.I):
        raw = '/' + raw.split('/', 4)[-1]
    return Path(raw).resolve()


def _file(value, label):
    path = _path(value)
    if not path.is_file():
        raise ValueError(f'{label}文件不可读：{path}')
    return path


def _resolve_runtime_files(model):
    """Resolve snapshot-relative files before OpenMC enters nested job directories."""
    import openmc
    def resolve(obj, attr):
        raw = getattr(obj, attr, None)
        if raw:
            setattr(obj, attr, str(_file(raw, attr)))
    resolve(model.materials, 'cross_sections')
    resolve(model.settings, 'weight_windows_file')
    for universe in model.geometry.get_all_universes().values():
        if isinstance(universe, openmc.DAGMCUniverse):
            resolve(universe, 'filename')
    for tally in model.tallies:
        for filter_ in tally.filters:
            mesh = getattr(filter_, 'mesh', None)
            if isinstance(mesh, openmc.UnstructuredMesh):
                resolve(mesh, 'filename')
    for source in model.settings.source:
        if isinstance(source, openmc.FileSource):
            resolve(source, 'path')
        elif isinstance(source, openmc.CompiledSource):
            resolve(source, 'library')


@contextmanager
def _directory(path):
    current = Path.cwd()
    path.mkdir(parents=True, exist_ok=True)
    os.chdir(path)
    try:
        yield
    finally:
        os.chdir(current)


def _dataset_name(material):
    return re.sub('[^a-zA-Z0-9]', '_', material.name or f'material {material.id}')


def configure_solver(model, cfg):
    """Apply only settings explicitly enabled for ordinary export/transport."""
    options = cfg.get('solverTasks', {})
    if not options.get('useMG') or cfg.get('toolTask') == 'solver-mgxs':
        return model
    model.settings.energy_mode = 'multi-group'
    model.materials.cross_sections = str(_path(options.get('mgLibrary')))
    for mat in model.materials:
        row = options.get('macroMaterials', {}).get(str(mat.id), {})
        original = mat.to_xml_element().find('macroscopic')
        default = original.get('name') if original is not None else _dataset_name(mat)
        name = row.get('dataset') or default
        scale = row.get('scale', mat.density if original is not None else 1.)
        if original is not None:
            mat.remove_macroscopic(default)
        mat.nuclides.clear()
        # OpenMC does not expose a public S(alpha,beta) removal method.
        mat._sab.clear()
        mat.add_macroscopic(name)
        mat.set_density('macro', finite_positive(scale, f'Material {mat.id} macro scale'))
    return model


def check_multigroup(model):
    import numpy as np
    import openmc
    issues = []
    def issue(level, message):
        issues.append(dict(level=level, scope='multi-group', message=message))
    try:
        filename = _file(model.materials.cross_sections or openmc.config.get('mg_cross_sections'), '多群 HDF5')
        lib = openmc.MGXSLibrary.from_hdf5(filename)
        datasets = {data.name: data for data in lib.xsdatas}
        edges = lib.energy_groups.group_edges
        if not np.isfinite(edges).all() or np.any(np.diff(edges) <= 0):
            raise ValueError('多群能量边界须为严格递增的有限值')
        issue('info', f'{lib.energy_groups.num_groups} 群；数据集：' + ', '.join(sorted(datasets)))
        for mat in model.materials:
            macro = mat.to_xml_element().find('macroscopic')
            names = [macro.get('name')] if macro is not None else mat.get_nuclides()
            if not names:
                issue('error', f'材料 {mat.id} 未指定多群数据集')
            for name in names:
                if name not in datasets:
                    issue('error', f'材料 {mat.id} 引用的多群数据集 {name} 不在库中')
                    continue
                data = datasets[name]
                if data.total is None or data.absorption is None or data.scatter_matrix is None:
                    issue('error', f'多群数据集 {name} 缺总截面、吸收或散射矩阵')
                if any(not np.all(np.isfinite(x)) for x in data.total if x is not None):
                    issue('error', f'多群数据集 {name} 含非有限总截面')
                temps = model.settings.temperature or {}
                temperature = mat.temperature or temps.get('default', 293.6)
                available = list(data.temperatures)
                nearest = min(abs(t-temperature) for t in available)
                if nearest > temps.get('tolerance', 10.) and not (
                    temps.get('method') == 'interpolation' and min(available) <= temperature <= max(available)):
                    issue('error', f'材料 {mat.id} 的 {temperature:g} K 超出多群数据温度 {available}')
        if model.settings.photon_transport:
            issue('error', '多群中子模式不支持耦合光子输运')
    except Exception as exc:
        issue('error', str(exc))
    return issues


def _mg_generation(model, options):
    if model.settings.energy_mode == 'multi-group':
        raise ValueError('制备 MGXS 需要当前工程采用连续能截面')
    path = Path('mgxs.h5').resolve()
    if path.exists():
        raise ValueError('本次运行目录已有 mgxs.h5，请另建运行记录')
    # OpenMC sanitizes material names before using them as HDF5 keys.
    # Include the ID if sanitization would merge e.g. different Chinese names.
    used = set()
    for mat in model.materials:
        name = _dataset_name(mat)
        if name in used:
            name = f'material_{mat.id}_{name}'
        if name in used:
            raise ValueError(f'多群数据集名重复：{name}')
        mat.name = name
        used.add(name)
    model.convert_to_multigroup(method=options.get('generationMethod', 'material_wise'),
        groups=options.get('groupStructure', 'CASMO-2'), nparticles=int(options.get('mgParticles', 2000)),
        mgxs_path=str(path))
    _require_mg(model)
    return path


def _require_mg(model):
    issues = check_multigroup(model)
    bad = [i['message'] for i in issues if i['level'] == 'error']
    if bad:
        raise ValueError('；'.join(bad))


def _mesh(model, options):
    import numpy as np
    import openmc
    if options.get('manualBounds'):
        lower, upper = options['lower'], options['upper']
    else:
        lower, upper = model.geometry.bounding_box
    if not np.isfinite([lower, upper]).all() or np.any(np.asarray(upper) <= lower):
        raise ValueError('几何没有有限包围盒，请在“空间网格”中填写采样边界')
    mesh = openmc.RegularMesh()
    mesh.lower_left, mesh.upper_right = lower, upper
    mesh.dimension = options.get('dimensions', [4, 4, 4])
    return mesh


def _transport(model, cfg, threads):
    model.export_to_xml()
    model.export_to_model_xml()
    return run_subprocess(model, cfg, SimpleNamespace(threads=threads, restart=None, debug=False)).resolve()


def _measure(name, value, unit=''):
    return {'name': name, 'value': value, 'unit': unit}


def _random_ray(model, cfg, options, threads, weight_windows):
    import numpy as np
    import openmc
    if model.settings.energy_mode != 'multi-group':
        _mg_generation(model, options)
    else:
        _require_mg(model)
    mesh = _mesh(model, options)
    limits = model.geometry.bounding_box
    if any(np.isfinite(lo) and a > lo + 1e-7 for a, lo in zip(mesh.lower_left, limits.lower_left)) or any(
            np.isfinite(hi) and b < hi - 1e-7 for b, hi in zip(mesh.upper_right, limits.upper_right)):
        raise ValueError('随机射线源的包围盒需覆盖整个几何')
    ray_source = openmc.IndependentSource(space=openmc.stats.Box(mesh.lower_left, mesh.upper_right),
        constraints={'domains': [model.geometry.root_universe]})
    model.settings.random_ray = dict(ray_source=ray_source, distance_active=finite_positive(options.get('rayActive',150), 'Active length'),
        distance_inactive=finite_positive(options.get('rayInactive',30), 'Dead zone'),
        source_region_meshes=[(mesh,[model.geometry.root_universe])], source_shape=options.get('rayShape','flat'))
    if model.settings.run_mode == 'fixed source':
        for src in model.settings.source:
            if not isinstance(src, openmc.IndependentSource) or not isinstance(src.energy, openmc.stats.Discrete) or (
                    src.angle is not None and not isinstance(src.angle, openmc.stats.Isotropic)):
                raise ValueError('随机射线固定源要求独立、各向同性、离散能量的中子源')
            if not isinstance(src.space, openmc.stats.Point) and 'domain_ids' not in src.constraints:
                raise ValueError('随机射线外源需使用点源或指定体域约束')
    model.settings.particles = int(options.get('rayParticles', 200))
    model.settings.inactive = int(options.get('rayInactiveBatches', 5))
    if model.settings.inactive >= model.settings.batches:
        raise ValueError('射线非活跃批数须小于工程总批数')
    # A separate flux tally guarantees tally and source-region mesh alignment.
    # The project tallies remain available to the ordinary transport run.
    flux = openmc.Tally(name='Random ray mesh flux')
    flux.filters = [openmc.MeshFilter(mesh)]
    flux.scores = ['flux']
    model.tallies = openmc.Tallies([flux])
    model.settings.weight_windows = []
    model.settings.weight_windows_file = None
    model.settings.weight_window_generators = []
    model.settings.weight_windows_on = False
    if weight_windows:
        if model.settings.run_mode != 'fixed source':
            raise ValueError('FW-CADIS 需要固定源模型')
        lib = openmc.MGXSLibrary.from_hdf5(model.materials.cross_sections)
        model.settings.weight_window_generators = [openmc.WeightWindowGenerator(mesh,
            energy_bounds=lib.energy_groups.group_edges, method='fw_cadis')]
    point = _transport(model, cfg, threads)
    artifacts = [point.name]
    if weight_windows:
        window = _file('weight_windows.h5','FW-CADIS 权窗')
        import h5py
        with h5py.File(window) as f:
            arrays = []
            f.visititems(lambda key, obj: arrays.append(obj[:]) if key.endswith('lower_ww_bounds') else None)
            if not arrays or not any(np.any(np.isfinite(x) & (x > 0)) for x in arrays):
                raise ValueError('FW-CADIS 输出未包含正的权窗下限')
        artifacts.append(window.name)
    else:
        from neutronics_results import inspect_statepoint
        inspect_statepoint(point, 'results', 'project.json' if Path('project.json').exists() else None)
    return [_measure('源区网格', ' × '.join(map(str,mesh.dimension)))], artifacts


def _chain(cfg, options):
    import openmc
    from openmc.deplete import Chain
    filename = _file(options.get('chainFile') or cfg.get('neutronics', {}).get('chainFile'), '核素链')
    openmc.config['chain_file'] = str(filename)
    return str(filename), Chain.from_xml(filename)


def _history(cfg, options, mode, *, dose=False):
    neutron_options = cfg.get('neutronics', {})
    override = options.get('history')
    power = mode != 'source-rate'
    if power and not override:
        raise ValueError('请选择功率历史，在时间表填写各步时长和功率 W')
    rows = override or neutron_options.get('schedule', [])
    times, values = schedule(dict(schedule=rows), value_key='value' if override else 'sourceRate', power=power)
    if dose:
        indices = dose_step_indices(rows, neutron_options.get('photonTimeIndices'))
        return times, values, indices
    return times, values


def _depletion(model, cfg, options, threads):
    import openmc.deplete as dep
    chain, chain_data = _chain(cfg, options)
    mode = options.get('depletionNorm','source-rate')
    times, rates = _history(cfg, options, mode)
    if model.settings.energy_mode == 'multi-group':
        raise ValueError('耦合燃耗需要连续能核素截面')
    if (mode == 'source-rate') != (model.settings.run_mode == 'fixed source'):
        raise ValueError('固定源燃耗使用源率，本征值燃耗使用功率')
    selected = options.get('burnMaterials',{})
    for mat in model.materials:
        if selected:
            mat.depletable = str(mat.id) in selected
            if mat.depletable:
                mat.volume = finite_positive(selected[str(mat.id)],'燃耗材料总体积')
        if mat.depletable:
            finite_positive(mat.volume or 0., f'燃耗材料 {mat.id} 总体积')
            if not set(mat.get_nuclides()) & set(chain_data.nuclide_dict):
                raise ValueError(f'材料 {mat.id} 无核素出现在燃耗链中')
    if not any(mat.depletable for mat in model.materials):
        raise ValueError('请在材料表勾选燃耗材料并填写材料的总有效体积')
    options_operator = dict(chain_file=chain, normalization_mode=mode, diff_burnable_mats=bool(options.get('splitRepeated')))
    previous = None
    target = Path('depletion_results.h5').resolve()
    if options.get('previousResults'):
        previous = _file(options['previousResults'],'燃耗续算库存')
        if previous == target or target.exists():
            raise ValueError('燃耗续算必须写入新的独立运行目录')
        options_operator['prev_results'] = dep.Results(previous)
    kwargs = dict(source_rates=rates) if mode == 'source-rate' else dict(power=rates)
    cls = {'predictor':dep.PredictorIntegrator, 'cecm':dep.CECMIntegrator}[options.get('integrator','predictor')]
    operator = dep.CoupledOperator(model, **options_operator)
    try:
        if previous:
            last = options_operator['prev_results'][-1]
            volumes,nuclides,_,materials = operator.get_results_info()
            if (sorted(last.index_mat,key=last.index_mat.get) != list(materials) or
                sorted(last.index_nuc,key=last.index_nuc.get) != list(nuclides)):
                raise ValueError('续算燃耗材料 ID 或链内核素及顺序与原库存不一致')
            if any(not math.isclose(last.volume[m],v,rel_tol=1.e-10) for m,v in volumes.items()):
                raise ValueError('燃耗材料有效体积与原库存不一致')
            # OpenMC appends by original time index. Seed the destination with
            # the actual previous steps, otherwise the HDF5 prefix is zero-filled.
            shutil.copyfile(previous,target)
            class ResumeIntegrator(cls):
                def _get_bos_data_from_restart(self, source_rate, bos_conc):
                    # Restart even after cooling or a file without saved
                    # reaction rates, with a new transport solve on the inventory.
                    return self._get_bos_data_from_operator(0,source_rate,bos_conc)
            cls = ResumeIntegrator
        integrator = cls(operator, times, timestep_units='s', **kwargs)
        for row in options.get('transfers', []):
            material = int(row['material'])
            if row.get('kind') == 'feed':
                integrator.add_external_source_rate(material, {row['component']:1.0}, float(row['rate']), 'g/s')
            else:
                dest = int(row['destination']) if row.get('destination') else None
                integrator.add_transfer_rate(material, [row['component']], float(row['rate']), '1/s', destination_material=dest)
        integrator.integrate(path='depletion_results.h5')
    finally:
        if model.is_initialized:
            operator.finalize()
    results = dep.Results('depletion_results.h5')
    records = []
    with open('depletion-inventory.csv','w',newline='',encoding='utf-8-sig') as stream:
        writer = csv.writer(stream)
        writer.writerow(['time_s','material','nuclide','atoms'])
        for step in results:
            for mat_id in step.index_mat:
                material = step.get_material(mat_id)
                activity = float(material.get_activity('Bq'))
                records.append(_measure(f'{float(step.time[0]):g} s · 材料 {mat_id} 活度',activity,'Bq'))
                for nuclide, atoms in material.get_nuclide_atoms().items():
                    writer.writerow([float(step.time[0]),mat_id,nuclide,atoms])
    return records, ['depletion_results.h5','depletion-inventory.csv']


def _compiled_particles(rows):
    from source_support import source_xml_root
    declarations = {}
    for row in rows:
        particle = row.get('particle')
        if row.get('xml'):
            root = source_xml_root(row['xml'])
            nodes = [root] if root.tag == 'source' else root.findall('source')
            for node in nodes:
                library = node.get('library') or node.findtext('library')
                if not library or node.get('type', 'compiled') != 'compiled':
                    continue
                key = (_path(library), node.get('parameters') or node.findtext('parameters') or '')
                values = {p for p in (node.get('particle') or node.findtext('particle'),
                                      particle if len(nodes) == 1 else None) if p}
                declarations.setdefault(key, set()).update(values or {None})
        elif row.get('type') == 'compiled' and row.get('library'):
            key = (_path(row['library']), row.get('parameters') or '')
            declarations.setdefault(key, set()).add(particle or None)
    return declarations


def _check_irradiation_sources(sources, cfg):
    import openmc
    compiled = {}
    if any(isinstance(src, openmc.CompiledSource) for src in sources):
        compiled = _compiled_particles(cfg.get('sources', []))
        mode = cfg.get('sourceDefinition', 'settingsXml' if cfg.get('preserveImportedSource') else 'basic')
        if mode == 'settingsXml':
            for key, values in _compiled_particles([{'xml':cfg['settingsXml']}]).items():
                explicit = values - {None}
                if explicit:
                    compiled[key] = (compiled.get(key, set()) - {None}) | explicit
    for i, source in enumerate(sources, 1):
        if isinstance(source, openmc.CompiledSource):
            key = (_path(source.library), source.parameters or '')
            values = compiled.get(key, set())
            label = f'编译源 {i}（{key[0].name}）'
            if not values or None in values:
                raise ValueError(f'{label} 缺少粒子类型声明，请在工程的粒子源条目中填写 particle')
            if len(values) != 1:
                raise ValueError(f'{label} 的粒子类型声明冲突：' + ', '.join(sorted(values)))
            particle = next(iter(values))
        elif isinstance(source, openmc.IndependentSource):
            label, particle = f'独立源 {i}', source.particle
        else:
            raise ValueError(f'辐照源 {i}（{type(source).__name__}）无法确认发射粒子类型')
        if particle != 'neutron':
            raise ValueError(f'{label} 声明为 {particle}，辐照阶段需要 neutron')


def _photon_model(model, cfg, options):
    import openmc
    if model.settings.run_mode != 'fixed source' or model.settings.energy_mode == 'multi-group':
        raise ValueError('停机光子计算需要连续能固定中子源')
    _check_irradiation_sources(model.settings.source, cfg)
    strength = finite_positive(sum(s.strength for s in model.settings.source),'中子源总权重')
    for src in model.settings.source:
        src.strength /= strength
    chain_path, chain = _chain(cfg, options)
    if not any('photon' in n.sources for n in chain.nuclides):
        raise ValueError('核素链缺少衰变光子能谱')
    known = openmc.data.DataLibrary.from_xml(model.materials.cross_sections or openmc.config.get('cross_sections'))
    elements = {openmc.data.ATOMIC_SYMBOL[openmc.data.zam(n)[0]] for m in model.geometry.get_all_materials().values() for n in m.get_nuclides()}
    for elem in elements:
        lib = known.get_by_material(elem, data_type='photon')
        if not lib or not Path(lib['path']).is_file():
            raise ValueError(f'缺少元素 {elem} 的光子相互作用数据')
    tallies = [t for t in model.tallies if any(isinstance(f,openmc.ParticleFilter) and list(f.bins)==['photon'] for f in t.filters)]
    if not tallies:
        raise ValueError('请从中子学响应模板添加光子剂量或仅光子的 Tally')
    times,rates,indices = _history(cfg,options,'source-rate',dose=True)
    return chain_path,tallies,times,rates,indices


def _transport_window_file(path, particle, required, directory='r2s-weight-windows'):
    """Select native HDF5 windows without expanding large bounds arrays into XML."""
    import h5py
    import numpy as np
    import openmc
    label = particle or 'D1S'
    path = _file(path, f'{label} 权窗')
    with h5py.File(path, 'r') as source:
        if (source.attrs.get('filetype') not in (b'weight_windows', 'weight_windows')
                or tuple(source.attrs.get('version', ()))[:1] != (1,)):
            raise ValueError(f'不是受支持的 OpenMC 权窗 HDF5 文件：{path}')
        windows = source['weight_windows']
        if not len(windows):
            raise ValueError(f'权窗 HDF5 文件中没有权窗：{path}')
        allowed = {particle} if particle else {'neutron', 'photon'}
        selected = {name: int(group['mesh'][()]) for name, group in windows.items()
                    if group['particle_type'].asstr()[()] in allowed}
        if not selected:
            if required:
                raise ValueError(f'{label} 权窗文件中没有 {" / ".join(sorted(allowed))} 权窗：{path}')
            return None

        # OpenMC assumes meshes with identical IDs in XML and HDF5 are the same
        # mesh, even if their dimensions, bounds, or mesh types differ.
        mesh_ids = set(selected.values())
        used = openmc.MeshBase.used_ids
        next_id = max(used | mesh_ids) + 1
        remap = {old: old for old in mesh_ids}
        for old in sorted(used & mesh_ids):
            remap[old] = next_id
            next_id += 1
        openmc.reserve_ids(remap.values(), openmc.MeshBase)
        if len(selected) == len(windows) and all(old == new for old, new in remap.items()):
            return path

        folder = Path(directory).resolve()
        folder.mkdir(exist_ok=True)
        with NamedTemporaryFile(prefix=f'{label}-', suffix='.h5', dir=folder, delete=False) as tmp:
            output = Path(tmp.name)
        try:
            with h5py.File(output, 'w') as dest:
                dest.attrs.update(source.attrs)
                meshes_out = dest.create_group('meshes')
                windows_out = dest.create_group('weight_windows')
                for old, new in remap.items():
                    source.copy(f'meshes/mesh {old}', meshes_out, name=f'mesh {new}')
                    meshes_out[f'mesh {new}'].attrs.modify('id', np.int32(new))
                for name, old in selected.items():
                    source.copy(windows[name], windows_out, name=name)
                    windows_out[name]['mesh'][()] = remap[old]
                meshes_out.attrs['ids'] = np.array(list(remap.values()), dtype='i4')
                meshes_out.attrs['n_meshes'] = np.uint64(len(remap))
                windows_out.attrs['ids'] = np.array([int(name.rsplit('_', 1)[-1]) for name in selected], dtype='i4')
                windows_out.attrs['n_weight_windows'] = np.uint64(len(selected))
        except BaseException:
            output.unlink(missing_ok=True)
            raise
        return output


def _r2s_settings(original, cfg, particle):
    settings = copy.copy(original)
    settings.photon_transport = particle == 'photon'
    variance = cfg.get('neutronics', {}).get('variance') or {}
    generation = variance.get('r2sGenerators', {}).get(particle)
    if generation:
        import openmc
        from neutronics import configure_magic
        configure_magic(settings, generation, particle, openmc)
        return settings
    if particle == 'photon' and variance.get('r2sPhotonSteps'):
        settings.weight_windows = []
        settings.weight_window_generators = []
        settings.weight_windows_file = None
        settings.weight_windows_on = False
        return settings
    override = variance.get('r2sNeutronFile' if particle == 'neutron' else 'r2sPhotonFile')
    settings.weight_windows = [w for w in original.weight_windows if not override and w.particle_type == particle]
    settings.weight_window_generators = [g for g in original.weight_window_generators
                                        if not override and g.particle_type == particle]
    path = override or original.weight_windows_file
    settings.weight_windows_file = _transport_window_file(path, particle, bool(override)) if path else None
    if override:
        settings.weight_windows_on = True
    elif not (settings.weight_windows or settings.weight_window_generators or settings.weight_windows_file):
        settings.weight_windows_on = False
    return settings


def _photon_time_settings(base, cfg, index, seconds):
    variance = cfg.get('neutronics', {}).get('variance') or {}
    rows = variance.get('r2sPhotonSteps') or []
    if not rows or variance.get('r2sGenerators', {}).get('photon'):
        return base
    matches = [r for r in rows if r['timeIndex'] == index and
               math.isclose(r['timeSeconds'], seconds, rel_tol=1e-12, abs_tol=1e-12)]
    if len(matches) != 1:
        raise ValueError(f'光子权窗清单未唯一匹配第 {index} 步（{seconds:g} s）。请核对时间表和权窗清单。')
    settings = copy.copy(base)
    settings.weight_windows_file = _transport_window_file(matches[0]['path'], 'photon', True)
    settings.weight_windows_on = True
    return settings


@contextmanager
def _r2s_window_report(cfg, workflow):
    """Verify each requested native MAGIC output against its own phase and mesh."""
    from runtime_support import verify_magic_windows
    variance = cfg['neutronics'].get('variance') or {}
    plans = dict(variance.get('r2sGenerators') or {})
    if transport_variance(cfg).get('mode') == 'magic':
        p = variance.get('particle', 'neutron')
        override = variance.get('r2sNeutronFile' if p == 'neutron' else 'r2sPhotonFile')
        if not override and not (p == 'photon' and variance.get('r2sPhotonSteps')):
            plans.setdefault(p, variance)
    verified = []
    if not plans:
        yield verified
        return
    cell = workflow == 'cell'
    opts = {} if cell else cfg.get('solverTasks', {})
    times, _, indices = _history(cfg, opts, 'source-rate', dose=True)
    stages = []
    if 'neutron' in plans:
        stages.append(('neutron', None, Path('activation-workflow/neutron_transport' if cell else workflow+'-neutron')))
    if 'photon' in plans:
        for index in indices:
            phases = f'activation-workflow/photon_transport/time_{index}' if cell else f'{workflow}-photons-{index}'
            stages.append(('photon', index, Path(phases)))
    def stamp(path):
        return (path.stat().st_mtime_ns, path.stat().st_size) if path.is_file() else None
    before = {folder:stamp(folder/'weight_windows.h5') for _, _, folder in stages}
    yield verified
    for particle, index, folder in stages:
        path = folder/'weight_windows.h5'
        record = dict(particle=particle)
        if index is not None:
            source = json.loads((folder/'photon-source.json').read_text(encoding='utf-8'))
            record.update(timeIndex=index, timeSeconds=source['timeSeconds'], photonRate=source['photonRate'])
            if source['timeIndex'] != index or not math.isclose(source['timeSeconds'], sum(times[:index]), rel_tol=1e-12):
                raise ValueError(f'第 {index} 步的衰变光子源时间与辐照历史不符')
            if source['photonRate'] == 0:
                verified.append(dict(record, state='zero_decay_photon_source'))
                continue
        checked = verify_magic_windows(path, before[folder], dict(plans[particle], particle=particle))
        verified.append({**checked, **record, 'state':'generated', 'path':path.as_posix()})
    write_json('r2s-weight-window-report.json', dict(schema=1, workflow=workflow, stages=verified))


@contextmanager
def _r2s_inventory_solver():
    """Integrate without forking after native OpenMC/MPI transport initialization."""
    import openmc.deplete.pool as pool
    previous = pool.USE_MULTIPROCESSING
    pool.USE_MULTIPROCESSING = False
    try:
        yield
    finally:
        pool.USE_MULTIPROCESSING = previous


@contextmanager
def _workflow_window_report(cfg, path):
    from runtime_support import verify_magic_windows
    plan = transport_variance(cfg) if cfg else {}
    checked = {}
    if plan.get('mode') != 'magic':
        yield checked
        return
    previous = (path.stat().st_mtime_ns, path.stat().st_size) if path.is_file() else None
    yield checked
    checked.update(verify_magic_windows(path, previous, plan))
    checked['path'] = path.resolve().relative_to(Path.cwd()).as_posix()
    write_json('weight-window-report.json', checked)


@contextmanager
def _neutron_window_output(settings, output_dir, report_cfg=None, **run_kwargs):
    """Retain generated windows before OpenMC cleans up its temporary MicroXS run."""
    if not settings.weight_window_generators:
        yield run_kwargs
        return
    output_dir = Path(output_dir)
    with _workflow_window_report(report_cfg, output_dir/'weight_windows.h5'), TemporaryDirectory() as work:
        yield dict(run_kwargs, cwd=work)
        output_dir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Path(work) / 'weight_windows.h5', output_dir / 'weight_windows.h5')


@contextmanager
def _geometry_only_windows(model):
    # OpenMC 0.15.3 retains native generator state across lib.finalize().
    # A geometry query must not initialize a generator before the transport run.
    original = model.settings
    model.settings = copy.copy(original)
    model.settings.weight_windows = []
    model.settings.weight_window_generators = []
    model.settings.weight_windows_file = None
    model.settings.weight_windows_on = False
    try:
        yield
    finally:
        model.settings = original


def _mesh_r2s(model,cfg,options,threads):
    from activation_groups import activation_energies, prepare_activation_data
    import openmc.deplete as dep
    import openmc
    from neutronics_results import inspect_statepoint
    chain,tallies,times,rates,indices = _photon_model(model,cfg,options)
    energies = activation_energies(cfg['neutronics'])
    mesh = _mesh(model, options)
    manager = dep.R2SManager(model,mesh)
    photon = manager.photon_model
    photon.tallies = openmc.Tallies(tallies)
    photon_base = _r2s_settings(photon.settings, cfg, 'photon')
    photon.settings = photon_base
    model.settings = _r2s_settings(model.settings, cfg, 'neutron')
    status('neutron_transport')
    samples = int(options.get('volumeSamples',10000))
    if model.settings.weight_window_generators:
        # Geometry volumes use ray tracing. Run the generator only in the
        # MicroXS transport subprocess and preserve its HDF5 before cleanup.
        phase = Path('mesh-neutron').resolve()
        phase.mkdir(exist_ok=True)
        with _geometry_only_windows(model):
            volumes = mesh.material_volumes(model, n_samples=samples)
        manager.results['mesh_material_volumes'] = volumes
        volumes.save(phase/'mesh_material_volumes.npz')
        domains = openmc.MeshMaterialFilter.from_volumes(mesh, volumes)
        with _neutron_window_output(model.settings, phase, threads=threads) as run_kwargs:
            fluxes, micros = dep.get_microxs_and_flux(model, domains, chain_file=chain, energies=energies,
                path_statepoint=phase/'statepoint.h5', path_input=phase/'model.xml', run_kwargs=run_kwargs)
        manager.results.update(fluxes=fluxes, micros=micros)
        prepare_activation_data(fluxes, micros, phase)
    else:
        manager.step1_neutron_transport('mesh-neutron',mat_vol_kwargs=dict(n_samples=samples),
            micro_kwargs=dict(chain_file=chain, energies=energies))
        prepare_activation_data(manager.results['fluxes'], manager.results['micros'],
                                'mesh-neutron', saved_by_manager=True)
    status('activation')
    with _r2s_inventory_solver():
        manager.step2_activation(times,rates,output_dir='mesh-inventory',operator_kwargs=dict(chain_file=chain))
    inventory = manager.results['depletion_results']
    run_root = Path.cwd()
    metrics = []
    artifacts = ['mesh-neutron/mesh_material_volumes.npz','mesh-neutron/micros.h5','mesh-inventory/depletion_results.h5']
    if model.settings.weight_window_generators:
        artifacts.append('mesh-neutron/weight_windows.h5')
    mmv = manager.results['mesh_material_volumes']
    with open('mesh-inventory.csv','w',encoding='utf-8-sig',newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['timeIndex','time_s','element_zero_based','material','volume_cm3','activity_Bq','decayHeat_W'])
        domains = [(k,m,v) for k in range(mmv.num_elements) for m,v in mmv.by_element(k) if m is not None]
        for index,step in enumerate(inventory):
            for (element,mat,vol),original in zip(domains,manager.results['activation_materials'],strict=True):
                activated = step.get_material(str(original.id))
                writer.writerow([index,float(step.time[0]),element,mat,vol,activated.get_activity('Bq'),activated.get_decay_heat('W')])
    artifacts.append('mesh-inventory.csv')
    for index in indices:
        sources = [s for s in manager.get_decay_photon_source_mesh(index) if s.strength > 0]
        total = sum(s.strength for s in sources)
        metrics.append(_measure(f'第 {index} 步衰变光子总源强',total,'光子/s'))
        folder = run_root / f'mesh-photons-{index}'
        folder.mkdir(exist_ok=True)
        stage = dict(timeIndex=index, timeSeconds=float(inventory[index].time[0]), photonRate=total)
        write_json(folder/'photon-source.json',stage)
        if not total:
            continue
        for source in sources:
            source.set_total_strength(source.strength / total)
        photon.settings = _photon_time_settings(photon_base, cfg, index, stage['timeSeconds'])
        photon.settings.source = sources
        stage_cfg = copy.deepcopy(cfg)
        stage_cfg.setdefault('neutronics',{}).update(workflow='transport',sourceRate=total)
        stage_cfg['decayPhotonNormalization'] = stage
        with _directory(folder):
            write_json('project.json',stage_cfg)
            point = _transport(photon,stage_cfg,threads)
            review = inspect_statepoint(point, 'results', 'project.json')
            for row in review['rows'][:12]:
                metrics.append(_measure(f"第 {index} 步 · {row['name']} · {row['bin']}",row['value'],row['unit']))
            artifacts += [str(point.relative_to(run_root)),f'mesh-photons-{index}/results/tally-results.csv']
            if photon.settings.weight_window_generators:
                artifacts.append(f'mesh-photons-{index}/weight_windows.h5')
    return metrics, artifacts


def _d1s(model,cfg,options,threads):
    import numpy as np
    import openmc
    from openmc.deplete import d1s
    from neutronics_results import normalization_volume, response_errors, scale_response
    chain,tallies,times,rates,indices = _photon_model(model,cfg,options)
    model.settings.photon_transport = True
    model.settings.use_decay_photons = True
    model.tallies = openmc.Tallies(tallies)
    radionuclides = d1s.prepare_tallies(model,chain_file=chain)
    if not radionuclides:
        raise ValueError('链文件和初始材料未产生可用的直接活化光子母核')
    with _workflow_window_report(cfg, Path('weight_windows.h5')) as window:
        point = _transport(model,cfg,threads)
    factors = d1s.time_correction_factors(radionuclides,times,rates)
    write_json('d1s-time-factors.json',{k:v.tolist() for k,v in factors.items()})
    metrics = []
    definitions = {int(t['id']):t.get('response',{}) for t in cfg.get('tallies',[])}
    options_volume = cfg.get('neutronics',{})
    mesh_volumes = {}
    with openmc.StatePoint(point) as sp, open('d1s-responses.csv','w',encoding='utf-8-sig',newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['timeIndex','time_s','tally','filters','nuclide','score','mean','std','unit',
                         'stdTransport','stdVolume','volumeCm3','volumeStdCm3'])
        for index in indices:
            for original in tallies:
                tally = sp.get_tally(id=original.id)
                corrected = d1s.apply_time_correction(tally,factors,index)
                ranges = [range(f.num_bins) for f in corrected.filters]
                for flat,bins in enumerate(itertools.product(*ranges)):
                    labels, bin_values = [], []
                    for f,j in zip(corrected.filters,bins):
                        if isinstance(f,openmc.EnergyFunctionFilter):
                            bin_values.append(None)
                            continue
                        value = f.bins[j]
                        labels.append(f'{f.short_name}={value}')
                        bin_values.append(np.atleast_1d(value))
                    _, volume, volume_std = normalization_volume(corrected.filters, bin_values, options_volume, mesh_volumes)
                    for n,nuc in enumerate(corrected.nuclides):
                        for s,score in enumerate(corrected.scores):
                            response = definitions.get(tally.id,{})
                            if response.get('kind') == 'dose' and not volume:
                                scale,unit = 1.,'pSv cm3/s'
                            elif score == 'flux' and not volume:
                                scale,unit = 1.,'particle cm/s'
                            else:
                                scale,unit,_ = scale_response(score,response,dict(sourceRate=1.),volume)
                            value = float(corrected.mean[flat,n,s])*scale
                            transport_std = float(corrected.std_dev[flat,n,s])*abs(scale)
                            volume_term,std = response_errors(value,transport_std,volume,volume_std,
                                volume is not None and (score=='flux' or response.get('kind')=='dose'))
                            writer.writerow([index,sum(times[:index]),tally.id,' '.join(labels),nuc,score,value,std,unit,
                                             transport_std,volume_term,volume,volume_std])
                            if len(metrics)<100:
                                metrics.append(_measure(f'第 {index} 步 · Tally {tally.id} · {" ".join(labels)} · {nuc} {score}',value,unit))
    artifacts = [point.name,'d1s-time-factors.json','d1s-responses.csv']
    if window:
        artifacts.extend([window['path'], 'weight-window-report.json'])
    return metrics,artifacts


def _eigen(model):
    if model.settings.run_mode != 'eigenvalue':
        raise ValueError('请先在运行设置中选择本征值模式并填写非活跃批数')


def _ifp(model,cfg,options,threads):
    import openmc
    _eigen(model)
    if model.settings.energy_mode == 'multi-group':
        raise ValueError('当前 IFP 任务需要连续能本征值输运；请取消使用多群库')
    generations = int(options.get('ifpGenerations',5))
    if not 1 <= generations <= (model.settings.inactive or 0):
        raise ValueError('IFP 回溯代数须位于 1 与非活跃批数之间')
    model.settings.ifp_n_generation = generations
    total = openmc.Tally(name='Studio IFP total')
    total.scores = ['ifp-time-numerator','ifp-beta-numerator','ifp-denominator']
    grouped = openmc.Tally(name='Studio IFP delayed groups')
    grouped.scores = ['ifp-beta-numerator']
    groups = list(range(1,int(options.get('delayedGroups',6))+1))
    grouped.filters = [openmc.DelayedGroupFilter(groups)]
    model.tallies.extend([total,grouped])
    point = _transport(model,cfg,threads)
    with openmc.StatePoint(point) as sp:
        read = sp.get_tally(id=total.id)
        lifetime,beta,den = [float(read.get_values(scores=[score]).item()) for score in total.scores]
        if den <= 0 or sp.keff.n <= 0:
            raise ValueError('IFP 分母或 k_eff 非正，不能得到动力学参数')
        metrics = [_measure('k_eff',float(sp.keff.n)),_measure('Λ_eff',lifetime/(den*sp.keff.n),'s'),_measure('β_eff',beta/den)]
        values = sp.get_tally(id=grouped.id).mean.ravel()
        metrics.extend(_measure(f'β_eff 第 {g} 群',float(v)/den) for g,v in zip(groups,values))
    return metrics,[point.name]


def read_power_normalization(state, filename):
    filename = Path(filename)
    meta = json.loads((filename.parent/'power-normalization.json').read_text(encoding='utf-8'))
    if not isinstance(meta,dict) or not meta.get('statepointSha256'):
        raise ValueError('历史功率记录缺少 Statepoint 的 SHA-256，不能核验功率换算')
    if meta['statepointSha256'] != digest(filename):
        raise ValueError('功率归一化记录的 SHA-256 与当前 Statepoint 不符')
    return _power_from_tally(state,meta)


def _power_from_tally(state, meta):
    try:
        tally = state.get_tally(id=int(meta['tallyId']))
        if (state.run_mode != 'eigenvalue' or tally.name != 'Studio global normalization energy' or
            tally.filters or list(tally.scores) != [meta['score']] or list(tally.nuclides) != ['total']):
            raise ValueError('功率归一化记录的计分 ID、定义或本征值模式不匹配')
        heating = finite_positive(tally.mean.item(),'全模型能量 eV/source')
        power = finite_positive(meta['powerW'],'总功率 W')
        if 'energyEVPerSource' in meta and not math.isclose(heating,float(meta['energyEVPerSource']),rel_tol=1.e-14):
            raise ValueError('功率归一化记录与 Statepoint 的实测全局能量不匹配')
    except (LookupError,TypeError,AttributeError) as exc:
        raise ValueError('无法从当前 Statepoint 验证功率归一化记录') from exc
    return dict(meta, energyEVPerSource=heating, sourceRate=power/(EV_J*heating))


def _power(model,cfg,options,threads):
    import openmc
    from neutronics_results import inspect_statepoint
    _eigen(model)
    score = options.get('powerScore','heating-local')
    if score not in ('heating','heating-local','kappa-fission','fission-q-recoverable'):
        raise ValueError('未知的归一化能量计分')
    if score=='heating' and not model.settings.photon_transport:
        raise ValueError('全局 heating 归一化需要启用耦合光子输运')
    if score=='heating-local' and model.settings.photon_transport:
        raise ValueError('耦合光子输运应选择 heating 以避免光子能量重复计入')
    tally = openmc.Tally(name='Studio global normalization energy')
    tally.scores = [score]
    model.tallies.append(tally)
    power = finite_positive(options.get('powerW',0),'总功率 W')
    point = _transport(model,cfg,threads)
    meta = dict(statepoint=point.name,statepointSha256=digest(point),tallyId=tally.id,powerW=power,score=score)
    with openmc.StatePoint(point) as sp:
        meta = _power_from_tally(sp,meta)
    write_json('power-normalization.json',meta)
    review = copy.deepcopy(cfg)
    review.setdefault('neutronics',{})['sourceRate'] = meta['sourceRate']
    write_json('power-review-project.json',review)
    inspect_statepoint(point,'results','power-review-project.json')
    return [_measure('归一化能量',meta['energyEVPerSource'],'eV/source'),_measure('功率',power,'W'),
        _measure('等效源率',meta['sourceRate'],'source/s')],[point.name,'power-normalization.json','results/tally-results.csv']


def run_solver_task(task,model,cfg,threads):
    import openmc
    options = cfg.get('solverTasks',{})
    if task == 'solver-inspect-mg':
        path = _file(options.get('mgLibrary'), '多群库')
        library = openmc.MGXSLibrary.from_hdf5(path)
        edges = library.energy_groups.group_edges
        metrics = [_measure('能群数', int(library.energy_groups.num_groups)),
                   _measure('能量范围', f'{edges[0]:g} – {edges[-1]:g}', 'eV')]
        for dataset in library.xsdatas:
            metrics.append(_measure(dataset.name, ', '.join(f'{t:g}' for t in dataset.temperatures), 'K'))
        report = dict(task=task,openmc=openmc.__version__,metrics=metrics,artifacts=[],libraryPath=str(path),
                      datasets=[data.name for data in library.xsdatas])
        write_json('solver-results.json',report)
        return report
    _resolve_runtime_files(model)
    # Internal conversion methods call "openmc" by name. Resolve it to the
    # selected environment, as for the direct subprocess entry point.
    executable = os.environ.get('OMCP_OPENMC') or cfg.get('openmc')
    if executable and Path(executable).is_file():
        os.environ['PATH'] = str(Path(executable).resolve().parent)+os.pathsep+os.environ.get('PATH','')
    if int(cfg.get('neutronics',{}).get('mpiRanks',1)) != 1:
        raise ValueError('专用求解任务使用单进程 OpenMP，请设置 MPI 进程数为 1')
    if task=='solver-mgxs':
        path = _mg_generation(model,options)
        model.export_to_model_xml('multigroup-model.xml')
        metrics = [_measure(f'材料 {mat.id}',mat.to_xml_element().find('macroscopic').get('name')) for mat in model.materials]
        artifacts = [path.name,'multigroup-model.xml']
    elif task in ('solver-randomray','solver-fw-cadis'):
        metrics,artifacts = _random_ray(model,cfg,options,threads,task=='solver-fw-cadis')
    else:
        methods = {'solver-depletion':_depletion,'solver-mesh-r2s':_mesh_r2s,'solver-instance-r2s':_instance_r2s,'solver-d1s':_d1s,
                   'solver-ifp':_ifp,'solver-power':_power}
        if task not in methods:
            raise ValueError(f'未知求解任务 {task}')
        if task in ('solver-mesh-r2s', 'solver-instance-r2s'):
            with _r2s_window_report(cfg, task.split('-')[1]) as windows:
                metrics,artifacts = methods[task](model,cfg,options,threads)
            if windows:
                artifacts.append('r2s-weight-window-report.json')
        else:
            metrics,artifacts = methods[task](model,cfg,options,threads)
    report = dict(task=task,openmc=openmc.__version__,metrics=metrics,artifacts=artifacts)
    if task == 'solver-mgxs':
        report['datasets'] = [mat.to_xml_element().find('macroscopic').get('name') for mat in model.materials]
        report['macroMaterials'] = {str(mat.id): dict(dataset=mat.to_xml_element().find('macroscopic').get('name'), scale=1.)
                                    for mat in model.materials}
    write_json('solver-results.json',report)
    return report
def _instance_regions(model, rows, samples, seed, cfg=None):
    from activation_regions import activation_regions
    options = copy.deepcopy(cfg or {})
    options.setdefault('geometryTasks', {}).setdefault('volume', {})['samples'] = samples
    return activation_regions(model, options, rows, measure=True)


def _instance_r2s(model,cfg,options,threads):
    from activation_groups import activation_energies, prepare_activation_data
    import numpy as np
    import openmc
    import openmc.deplete as dep
    from neutronics_results import inspect_statepoint
    chain,tallies,times,rates,indices = _photon_model(model,cfg,options)
    photon_settings = _r2s_settings(model.settings, cfg, 'photon')
    model.settings = _r2s_settings(model.settings, cfg, 'neutron')
    energies = activation_energies(cfg['neutronics'])
    samples=int(options.get('volumeSamples',10000))
    if samples < 1:
        raise ValueError('体积采样数必须为正')
    status('instance_volumes')
    regions=_instance_regions(model,options.get('instanceRows',[]),samples,int(model.settings.seed or 1),cfg)
    cells=model.geometry.get_all_cells()
    material_ids=model.geometry.get_all_materials()
    chain_nuclides=set(dep.Chain.from_xml(chain).nuclide_dict)
    for mat_id in {r['materialId'] for r in regions}:
        missing=set(material_ids[mat_id].get_nuclides())-chain_nuclides
        if missing:
            raise ValueError(f'所选实例材料 {mat_id} 的核素不在活化链中：'+', '.join(sorted(missing)))
    bins=[(r['cell'],r['instance']) for r in regions]
    domain_filter=openmc.CellInstanceFilter(bins)
    status('neutron_transport')
    with _neutron_window_output(model.settings, 'instance-neutron', threads=threads) as run_kwargs:
        fluxes,micros=dep.get_microxs_and_flux(model,domain_filter,chain_file=chain,energies=energies,
            path_statepoint='instance-neutron.h5',path_input='instance-neutron.xml',run_kwargs=run_kwargs)
    prepare_activation_data(fluxes, micros, 'instance-neutron')
    neutron_generator = bool(model.settings.weight_window_generators)
    mats=openmc.Materials()
    for region,flux in zip(regions,fluxes,strict=True):
        if not np.any(flux>0):
            raise ValueError(f"实例 {region['path']} 的中子通量没有正计数，请核对源位置或增加历史数")
        cell=cells[region['cell']]
        material=(cell.fill[region['instance']] if cell.fill_type=='distribmat' else cell.fill).clone()
        material.volume=region['volumeCm3']
        material.name=region['path']
        material.depletable=True
        mats.append(material)
        region.update(activationMaterialId=material.id,fluxNeutronCmPerSource=float(np.sum(flux)))
    mats.export_to_xml('instance-materials.xml')
    write_json('instance-regions.json',dict(regions=regions))
    status('activation')
    with _r2s_inventory_solver():
        dep.PredictorIntegrator(dep.IndependentOperator(mats,fluxes,micros,chain_file=chain,normalization_mode='source-rate'),
                                times,source_rates=rates,timestep_units='s').integrate(final_step=False,path='instance-inventory.h5')
    results=dep.Results('instance-inventory.h5')
    model.tallies=openmc.Tallies(tallies)
    model.settings = photon_settings
    root=Path.cwd()
    metrics=[_measure(r['path']+' 有效体积',r['volumeCm3'],'cm³') for r in regions]
    files=['instance-regions.json','instance-materials.xml','instance-neutron.xml','instance-neutron.h5','instance-inventory.h5','instance-inventory.csv']
    files.extend(['instance-neutron/fluxes.npy', 'instance-neutron/micros.h5'])
    if neutron_generator:
        files.append('instance-neutron/weight_windows.h5')
    with open('instance-inventory.csv','w',encoding='utf-8-sig',newline='') as f:
        writer=csv.writer(f)
        writer.writerow(['timeIndex','time_s','cell','instance','volume_cm3','activity_Bq','decayHeat_W'])
        for i,step in enumerate(results):
            for r in regions:
                mat=step.get_material(str(r['activationMaterialId']))
                writer.writerow([i,step.time[0],r['cell'],r['instance'],mat.volume,mat.get_activity('Bq'),mat.get_decay_heat('W')])
    for idx in indices:
        status('decay_photon_transport',timeIndex=idx)
        stage_cfg=copy.deepcopy(cfg)
        responses=stage_cfg.setdefault('neutronics',{})
        responses['instanceVolumes']={f"{r['cell']}:{r['instance']}":r['volumeCm3'] for r in regions}
        responses['instanceVolumeStdCm3']={f"{r['cell']}:{r['instance']}":r['volumeStdCm3']
                                         for r in regions if 'volumeStdCm3' in r}
        for cid in {r['cell'] for r in regions}:
            selected=[r for r in regions if r['cell']==cid]
            if len(selected)==cells[cid].num_instances:
                responses.setdefault('cellVolumes',{})[str(cid)]=sum(r['volumeCm3'] for r in selected)
                errors=responses.setdefault('cellVolumeStdCm3',{})
                sampled_errors=[r['volumeStdCm3'] for r in selected if 'volumeStdCm3' in r]
                if sampled_errors:
                    errors[str(cid)]=math.hypot(*sampled_errors)
                elif cells[cid].num_instances!=1 or not math.isclose(cfg.get('neutronics',{}).get('cellVolumes',{}).get(str(cid),0),selected[0]['volumeCm3']):
                    errors.pop(str(cid),None)
        from activation_regions import photon_sources
        sources, strengths, total = photon_sources(regions, [results[idx].get_material(str(r['activationMaterialId']))
            for r in regions], cells, root/f'instance-photons-{idx}', root)
        metrics.append(_measure(f'第 {idx} 步衰变光子总源强',total,'光子/s'))
        stage=dict(timeIndex=idx,timeSeconds=float(results[idx].time[0]),photonRate=total,domains=strengths)
        if total:
            model.settings = _photon_time_settings(photon_settings, cfg, idx, stage['timeSeconds'])
        with _directory(root/f'instance-photons-{idx}'):
            responses.update(workflow='transport',sourceRate=total)
            stage_cfg['decayPhotonNormalization']=stage
            write_json('project.json',stage_cfg)
            write_json('photon-source.json',stage)
            files.append(f'instance-photons-{idx}/photon-source.json')
            if total:
                model.settings.source=sources
                point=_transport(model,stage_cfg,threads)
                review=inspect_statepoint(point,'results','project.json')
                files.extend([str(point.relative_to(root)),f'instance-photons-{idx}/results/tally-results.csv'])
                if model.settings.weight_window_generators:
                    files.append(f'instance-photons-{idx}/weight_windows.h5')
                for r in review['rows'][:20]:
                    metrics.append(_measure(f"第 {idx} 步 · {r['name']} · {r['bin']}",r['value'],r['unit']))
    return metrics,files

