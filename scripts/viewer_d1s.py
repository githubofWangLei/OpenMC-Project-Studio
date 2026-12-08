"""Read time-corrected Studio D1S responses without reopening the transport statepoint."""
import csv
import json
import math
import re
from xml.etree import ElementTree as ET

from neutronics import schedule


def tally_metadata(folder):
    # Both files are written from the transport model by solver_tasks._transport.
    for name in ('tallies.xml', 'model.xml'):
        if (folder / name).is_file():
            root = ET.parse(folder / name).getroot()
            if root.tag == 'model':
                root = root.find('tallies')
            if root is not None:
                break
    else:
        return {}
    filters = {f.get('id'): f for f in root.findall('filter')}
    meshes = {m.get('id'): m for m in root.findall('mesh')}
    result = {}
    for t in root.findall('tally'):
        ident = int(t.get('id'))
        meta = result[ident] = dict(id=ident, name=t.get('name', ''))
        found = [filters.get(i) for i in t.findtext('filters', '').split()]
        found = [f for f in found if f is not None and f.get('type', '').startswith('mesh')]
        if len(found) == 1 and found[0].get('type') == 'mesh':
            mesh = meshes.get(found[0].findtext('bins', '').strip())
            if mesh is not None:
                meta['meshAxesCm'] = mesh_axes(mesh, found[0])
    return result


def mesh_axes(mesh, mesh_filter):
    def numbers(node, key):
        return [float(x) for x in (node.get(key) or node.findtext(key, '')).split()]
    if any(numbers(mesh_filter, 'rotation')):
        return None
    kind = mesh.get('type', 'regular')
    if kind == 'rectilinear':
        axes = [numbers(mesh, axis + '_grid') for axis in 'xyz']
    elif kind == 'regular':
        dims = [int(n) for n in mesh.findtext('dimension', '').split()]
        lower, upper = numbers(mesh, 'lower_left'), numbers(mesh, 'upper_right')
        if len(dims) != 3 or min(dims) < 1 or len(lower) != 3:
            return None
        widths = numbers(mesh, 'width')
        if len(upper) == 3:
            widths = [(hi-lo)/n for hi, lo, n in zip(upper, lower, dims)]
        if len(widths) != 3:
            return None
        axes = [[lo+i*width for i in range(n+1)] for lo, width, n in zip(lower, widths, dims)]
    else:
        return None
    shift = numbers(mesh_filter, 'translation') or [0., 0., 0.]
    if len(shift) == 3 and all(len(axis) > 1 for axis in axes):
        return [[x+delta for x in axis] for axis, delta in zip(axes, shift)]


def time_catalog(folder, times):
    history = {}
    config = folder / 'project.json'
    if config.is_file():
        try:
            project = json.loads(config.read_text(encoding='utf-8-sig'))
            override = project.get('solverTasks', {}).get('history')
            rows = override or project.get('neutronics', {}).get('schedule', [])
            durations, rates = schedule(dict(schedule=rows), value_key='value' if override else 'sourceRate')
            elapsed = cooling = 0.
            for step, (duration, rate) in enumerate(zip(durations, rates), 1):
                elapsed += duration
                cooling = 0. if rate else cooling + duration
                if step in times and math.isclose(times[step], elapsed, rel_tol=1e-12):
                    history[step] = dict(stage='irradiation') if rate else dict(stage='cooling', coolingSeconds=cooling)
        except (OSError, ValueError, TypeError, KeyError):
            pass  # The recorded cumulative seconds are sufficient for a standalone CSV.
    return [dict(timeIndex=i, timeSeconds=times[i], **history.get(i, {})) for i in sorted(times)]


MESH = re.compile(r'(?:^|(?<=\s))Mesh=[(\[]\s*(\d+)[,\s]+(\d+)[,\s]+(\d+)\s*[)\]](?=\s|$)')
CELL = re.compile(r'(?:^|\s)Cell=(\d+)(?=\s|$)')


def corrected_rows(path, times):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        reader = csv.DictReader(stream)
        required = {'timeIndex', 'time_s', 'tally', 'filters', 'nuclide', 'score', 'mean', 'std', 'unit'}
        if not required.issubset(reader.fieldnames or ()):
            raise ValueError('D1S 响应表的列不完整，需提供步末、时间、响应值、误差与单位。')
        for row in reader:
            step, seconds = int(row['timeIndex']), float(row['time_s'])
            if step < 1 or not math.isfinite(seconds) or seconds < 0 or times.setdefault(step, seconds) != seconds:
                raise ValueError(f'D1S 第 {reader.line_num} 行的步末时刻无效或与同一步不一致。')
            label = row['filters']
            hit = MESH.search(label)
            if hit:
                xyz = tuple(map(int, hit.groups()))
                other = ' '.join(s for s in (label[:hit.start()].strip(), label[hit.end():].strip()) if s)
                label = f'Mesh={list(xyz)}' + ('; '+other if other else '')
            cell = CELL.search(row['filters'])
            def error_column(key):
                value = row.get(key)
                return None if not value or value.strip().lower() == 'nan' else value
            yield dict(tallyId=row['tally'], score=row['score'], nuclide=row['nuclide'], unit=row['unit'],
                       timeIndex=step, bin=label, cellId=int(cell[1]) if cell else None, value=row['mean'],
                       valueStd=error_column('std'), valueStdTransport=error_column('stdTransport'),
                       valueStdVolume=error_column('stdVolume'), volumeCm3=row.get('volumeCm3'),
                       volumeStdCm3=error_column('volumeStdCm3'))
