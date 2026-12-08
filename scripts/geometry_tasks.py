"""OpenMC stochastic volumes and geometry plotting, with coordinates in cm."""
import csv
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile

import h5py
import numpy as np
import openmc
from PIL import Image
from lxml import etree as ET

from runtime_support import status, write_json


def _vector(values, length, label):
    result = np.asarray(values, dtype=float)
    if result.shape != (length,) or not np.isfinite(result).all():
        raise ValueError(f'{label} requires {length} finite values')
    return result


def _integer(number, minimum, label):
    if isinstance(number, bool) or int(number) != number or not minimum <= number <= 2147483647:
        raise ValueError(f'{label} must be an integer in {minimum}..2147483647')
    return int(number)


def _bounds(geometry, options):
    auto = options.get('autoBounds', True)
    if auto:
        lo, hi = map(np.asarray, geometry.bounding_box)
        if not np.isfinite([lo, hi]).all():
            raise ValueError('模型的全局包围盒含无穷边界，请取消自动范围并输入全局坐标 (cm)。')
    else:
        lo = _vector(options.get('lower'), 3, 'Lower corner')
        hi = _vector(options.get('upper'), 3, 'Upper corner')
    if np.any(lo >= hi):
        raise ValueError('每个方向的上边界均须大于下边界。')
    return lo, hi


def _domains(model, kind):
    if kind == 'cell':
        return model.geometry.get_all_cells()
    if kind == 'material':
        domains = model.geometry.get_all_materials()
        if any(isinstance(u, openmc.DAGMCUniverse) for u in model.geometry.get_all_universes().values()):
            domains.update({m.id: m for m in model.materials})
        return domains
    if kind == 'universe':
        return model.geometry.get_all_universes()
    raise ValueError('Unknown domain type: ' + str(kind))


def _selected(domains, ids):
    ids = list(dict.fromkeys(_integer(i, 0, 'Domain ID') for i in ids))
    missing = sorted(set(ids) - domains.keys())
    if missing:
        raise ValueError('当前 OpenMC 几何中找不到所选编号：' + str(missing))
    return [domains[i] for i in ids] if ids else list(domains.values())


def _color(ident):
    # Odd multiplier permutes all 24-bit colors. Reserve visual markers below.
    rgb = (ident * 0x9e3779 + 0x487aaa) & 0xffffff
    if rgb in (0xffffff, 0xff00ff):
        rgb ^= 0x010001
    return tuple((rgb >> shift) & 255 for shift in (16, 8, 0))


def _volume(task_model, options, folder):
    kind = options.get('domain', 'cell')
    domains = _domains(task_model, kind)
    selected = _selected(domains, options.get('ids', []))
    if not selected:
        raise ValueError('没有可计算的域。')
    if any(isinstance(domain, openmc.DAGMCUniverse) for domain in selected):
        raise ValueError('OpenMC 的 VolumeCalculation 无法接受 DAGMCUniverse 对象，请改选可识别的域。')
    lo, hi = _bounds(task_model.geometry, options)
    samples = _integer(options.get('samples', 1000000), 1, 'Samples')
    calc=openmc.VolumeCalculation(selected, samples, lo, hi)
    threshold=float(options.get('relativeErrorTarget',0))
    if not np.isfinite(threshold) or not 0<=threshold<=1:
        raise ValueError('相对误差应在 0 至 1 之间')
    if threshold>0:calc.set_trigger(threshold,'rel_err')
    task_model.settings.volume_calculations = [calc]
    task_model.settings.output = {'path': str(folder)}
    return dict(domain=kind, samples=samples, relativeErrorTarget=threshold, lower=lo.tolist(), upper=hi.tolist(),
                autoBounds=options.get('autoBounds', True)), domains


def _volume_result(details, domains, folder):
    artifact = folder / 'volume_1.h5'
    calc = openmc.VolumeCalculation.from_hdf5(artifact)
    rows = []
    for ident, estimate in sorted(calc.volumes.items()):
        mean, sigma = float(estimate.n), float(estimate.s)
        rows.append(dict(id=int(ident), name=domains[ident].name, volumeCm3=mean,
                         stdDevCm3=sigma, relativeError=sigma / mean if mean > 0 else None))
    table = folder / 'volume.csv'
    with table.open('w', encoding='utf-8-sig', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=['id', 'name', 'volumeCm3', 'stdDevCm3', 'relativeError'])
        writer.writeheader()
        writer.writerows(rows)
    with (folder/'volume-atoms.csv').open('w',encoding='utf-8-sig',newline='') as stream:
        writer=csv.writer(stream);writer.writerow(['id','nuclide','atoms','stdDevAtoms'])
        for row in rows:
            entries=calc.atoms.get(row['id'],{})
            row['atoms']={name:[float(n.n),float(n.s)] for name,n in entries.items()}
            for name,(count,error) in row['atoms'].items():writer.writerow([row['id'],name,count,error])
    return dict(**details, rows=rows, iterations=int(calc.iterations or 1), artifact=str(artifact), table=str(table))


def _setup_plot(model, options, folder):
    kind = options.get('type', 'slice')
    color_by = options.get('colorBy', 'cell')
    if color_by not in ('cell', 'material'):
        raise ValueError('Unknown color domain: ' + str(color_by))
    basis = options.get('basis', 'xy')
    if basis not in ('xy', 'xz', 'yz'):
        raise ValueError('Unknown plot basis: ' + str(basis))
    lo, hi = _bounds(model.geometry, options)
    center = .5 * (lo + hi)
    widths = (hi - lo) * (1.05 if options.get('autoBounds', True) else 1)
    dimension = 3 if kind == 'voxel' else 2
    pixels = options.get('voxels', [80, 80, 80]) if kind == 'voxel' else options.get('pixels', [600, 600])
    if len(pixels) != dimension:
        raise ValueError(f'Expected {dimension} dimensions')
    pixels = [_integer(v, 1, 'Pixel count') for v in pixels]
    domains = _domains(model, color_by)
    if kind in ('slice', 'voxel'):
        cls = getattr(openmc, 'SlicePlot' if kind == 'slice' else 'VoxelPlot', None)
        plot = cls() if cls else openmc.Plot()
        if not cls:
            plot.type = kind
        if kind == 'slice':
            axes = ['xyz'.index(c) for c in basis]
            normal = 3 - sum(axes)
            if options.get('sliceCoord') is not None:
                coord = float(options['sliceCoord'])
                if not math.isfinite(coord):
                    raise ValueError('Invalid slice coordinate')
                center[normal] = coord
            plot.width = widths[axes].tolist()
            plot.basis = basis
            plot.show_overlaps = options.get('overlaps', False)
            plot.overlap_color = (255, 0, 255)
            plot.background = (255, 255, 255)
        else:
            plot.width = widths.tolist()
        plot.origin = center.tolist()
    elif kind in ('solid', 'wireframe'):
        cls = getattr(openmc, 'SolidRayTracePlot' if kind == 'solid' else 'WireframeRayTracePlot', None)
        if cls is None:
            raise ValueError(f'当前 OpenMC Python 接口不提供 {kind} 光线追踪。')
        plot = cls()
        camera = center + max(widths) * np.array([1.4, -1.7, 1.25])
        target = center
        if not options.get('autoCamera', True):
            camera = _vector(options.get('camera'), 3, 'Camera position')
            target = _vector(options.get('lookAt'), 3, 'Look at')
        direction = target - camera
        if not np.any(direction):
            raise ValueError('视点和观察目标不能重合。')
        if np.linalg.norm(np.cross(direction, [0, 0, 1])) < 1e-8 * np.linalg.norm(direction):
            plot.up = (0, 1, 0)
        plot.camera_position = camera.tolist()
        plot.look_at = target.tolist()
        plot.orthographic_width = float(np.linalg.norm(widths) * max(1, pixels[0]/pixels[1]))
        selected = _selected(domains, options.get('ids', []))
        if kind == 'solid':
            if color_by == 'cell' and not options.get('ids'):
                selected = [c for c in selected if c.fill_type in ('material', 'distribmat')] or selected
            if not selected:
                raise ValueError('实体投影没有可显示的栅元或材料。')
            plot.opaque_domains = selected
        else:
            plot.wireframe_domains = selected
            opacity = float(options.get('opacity', 0.15))
            if not math.isfinite(opacity) or opacity < 0:
                raise ValueError('线框图衰减系数必须为非负有限数。')
            plot.xs = {d: opacity if d in selected else 0. for d in domains.values()}
    else:
        raise ValueError('Unknown geometry plot type: ' + str(kind))
    plot.color_by = color_by
    if kind != 'voxel':
        plot.colors = {d: _color(d.id) for d in domains.values()}
    plot.pixels = pixels
    plot.filename = str(folder / kind)
    model.plots = openmc.Plots([plot])
    legend = [dict(id=d.id, name=d.name, color='#%02x%02x%02x' % _color(d.id))
              for d in sorted(domains.values(), key=lambda d: d.id)]
    details = dict(type=kind, colorBy=color_by, pixels=pixels, legend=legend, basis=basis,
                   origin=center.tolist(), width=plot.width if kind in ('slice', 'voxel') else widths.tolist())
    if kind in ('solid', 'wireframe'):
        details.update(camera=plot.camera_position, lookAt=plot.look_at, orthographicWidth=plot.orthographic_width)
    return details


def _voxel_artifacts(source, folder):
    # VTK cell data has x varying fastest. OpenMC stores a C-order (z,y,x) array.
    vti = source.with_suffix('.vti')
    preview = folder / (source.stem + '-mid-xy.png')
    with h5py.File(source) as handle:
        nx, ny, nz = map(int, handle.attrs['num_voxels'])
        data = handle['data']
        if data.shape != (nz, ny, nx):
            raise ValueError('Unexpected OpenMC voxel array dimensions')
        extent = f'0 {nx} 0 {ny} 0 {nz}'
        origin = ' '.join(map(str, handle.attrs['lower_left']))
        spacing = ' '.join(map(str, handle.attrs['voxel_width']))
        header = (f'<VTKFile type="ImageData" version="1.0" byte_order="LittleEndian" header_type="UInt64">'
                  f'<ImageData WholeExtent="{extent}" Origin="{origin}" Spacing="{spacing}">'
                  f'<Piece Extent="{extent}"><CellData Scalars="id">'
                  '<DataArray type="Int32" Name="id" format="appended" offset="0"/>'
                  '</CellData></Piece></ImageData><AppendedData encoding="raw">_')
        with vti.open('wb') as out:
            out.write(header.encode('ascii'))
            out.write(struct.pack('<Q', 4 * nx * ny * nz))
            for k in range(nz):
                out.write(np.asarray(data[k], dtype='<i4').tobytes())
            out.write(b'</AppendedData></VTKFile>')
        ids, inverse = np.unique(data[nz // 2][::-1, :], return_inverse=True)
        palette = np.array([_color(int(i)) if i >= 0 else (255, 255, 255) for i in ids], dtype=np.uint8)
        Image.fromarray(palette[inverse.reshape(ny, nx)]).save(preview)
    return str(vti), str(preview)


def _plot_result(details, folder):
    kind = details['type']
    stem = details.get('stem', kind)
    if kind == 'voxel':
        artifact = folder / (stem + '.h5')
        vti, preview = _voxel_artifacts(artifact, folder)
        return dict(**details, artifact=str(artifact), preview=preview, vtk=vti)
    png = folder / (stem + '.png')
    if not png.exists():
        # Builds without libpng emit PPM; keep the original and provide a Qt-readable PNG.
        with Image.open(folder / (stem + '.ppm')) as img:
            img.save(png)
    with Image.open(png) as img:
        if details.get('pixels') and list(img.size) != details['pixels']:
            raise ValueError('内核图像尺寸与任务参数不符。')
        img.verify()
    return dict(**details, artifact=str(png), preview=str(png))


def _imported_plots(xml, folder, path):
    """Keep original plot XML options while confining every output to the run."""
    if not xml:
        raise ValueError('工程没有导入的 plots XML。')
    root = ET.fromstring(xml.encode(), ET.XMLParser(resolve_entities=False, no_network=True))
    if root.tag != 'plots':
        root = root.find('plots')
    if root is None or not root.findall('plot'):
        raise ValueError('工程没有导入的 plot 定义。')
    inputs = ET.parse(path)
    plots = []
    types = {'slice': 'slice', 'voxel': 'voxel', 'wireframe_raytrace': 'wireframe', 'solid_raytrace': 'solid'}
    for i, node in enumerate(root.findall('plot')):
        kind = node.get('type') or node.findtext('type') or 'slice'
        if kind not in types:
            raise ValueError('所选版本暂不能读取的绘图类型：' + kind)
        stem = 'plot-' + str(i + 1)
        original = node.get('filename') or node.findtext('filename') or ''
        filename = node.find('filename')
        if filename is not None:
            node.remove(filename)
        node.set('filename', str(folder / stem))
        pixels = (node.get('pixels') or node.findtext('pixels') or '').split()
        plots.append(dict(type=types[kind], stem=stem, id=int(node.get('id') or node.findtext('id')),
                          sourceFilename=original, pixels=[int(v) for v in pixels],
                          colorBy=node.get('color_by') or node.findtext('color_by') or 'cell'))
    inputs.getroot().append(root)
    inputs.write(path, encoding='utf-8', xml_declaration=True)
    return plots


def run_geometry_task(task, model, cfg, threads):
    """Run inside the exported project directory so relative geometry assets resolve."""
    if task not in ('kernel-volume', 'kernel-plot'):
        raise ValueError('Unknown geometry task: ' + str(task))
    Path('geometry-results.json').unlink(missing_ok=True)
    volume = task == 'kernel-volume'
    options = cfg.get('geometryTasks', {}).get('volume' if volume else 'plot', {})
    folder = Path(tempfile.mkdtemp(prefix=task + '-', dir='.')).resolve().relative_to(Path.cwd())
    settings = openmc.Settings()
    settings.run_mode = 'volume' if volume else 'plot'
    settings.seed = model.settings.seed or cfg.get('seed', 1)
    if volume:
        # Keep the volume sample separate from the transport histories in this project.
        import hashlib
        base_seed = int(settings.seed)
        digest = hashlib.sha256(f'OpenMCStudio:volume:{base_seed}'.encode('ascii')).digest()
        settings.seed = (int.from_bytes(digest[:8], 'big') >> 1) | 1
        if settings.seed == base_seed:
            settings.seed = 3 if base_seed == 1 else 1
    task_model = openmc.Model(geometry=model.geometry, materials=model.materials, settings=settings)
    if volume:
        details, domains = _volume(task_model, options, folder)
    elif options.get('type') == 'imported':
        task_model.tallies = model.tallies
        # Mesh overlay definitions can also live in settings (entropy, UFS).
        if model.settings.entropy_mesh is not None:
            task_model.settings.entropy_mesh = model.settings.entropy_mesh
        if model.settings.ufs_mesh is not None:
            task_model.settings.ufs_mesh = model.settings.ufs_mesh
    else:
        details = _setup_plot(task_model, options, folder)
    path = folder.with_suffix('.xml')
    task_model.export_to_model_xml(path)
    imported = not volume and options.get('type') == 'imported'
    if imported:
        definitions = _imported_plots(cfg.get('plotsXml'), folder, path)
    exe = os.environ.get('OMCP_OPENMC') or cfg.get('openmc') or 'openmc'
    command = [exe, '--volume' if volume else '-p', '-s', str(_integer(threads, 1, 'Threads')), str(path)]
    status('running', task=task)
    subprocess.run(command, check=True)
    if imported:
        outputs = [_plot_result(item, folder) for item in definitions]
        result = dict(type='imported', outputs=outputs, artifact=outputs[0]['artifact'])
    else:
        result = _volume_result(details, domains, folder) if volume else _plot_result(details, folder)
    result.update(task=task, input=str(path), openmc=openmc.__version__, seed=settings.seed)
    write_json('geometry-results.json', result)
    status('finished', task=task)
    return result
