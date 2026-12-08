"""Indexed, read-only OpenMC results for the Qt viewer. Commands travel as JSON lines."""
from array import array
import argparse
import contextlib
import csv
import json
import math
import os
from pathlib import Path
import re
import shutil
import sqlite3
import struct
import sys
import tempfile

MESH_BIN = re.compile(r'Mesh=\[\s*(\d+),\s*(\d+),\s*(\d+)\s*\]')
NUMERIC = ('mean', 'std', 'value', 'valueStd', 'valueRelativeError', 'relativeError',
           'valueStdTransport', 'valueStdVolume', 'volumeCm3', 'volumeStdCm3')


def spatial_bin(label):
    parts = label.split('; ')
    matches = [(i, MESH_BIN.fullmatch(part)) for i, part in enumerate(parts)]
    hits = [(i, m) for i, m in matches if m]
    if len(hits) != 1:
        return (0, 0, 0), ''
    i, match = hits[0]
    return tuple(map(int, match.groups())), '; '.join(parts[:i] + parts[i + 1:])


def old_axes(samples, dims):
    # Before 0.12 only RegularMesh centres in the local mesh frame were recorded.
    axes = []
    for centers, n in zip(samples, dims):
        if len(centers) < 2:
            return None
        lo, hi = min(centers), max(centers)
        step = (centers[hi] - centers[lo]) / (hi - lo)
        origin = centers[lo] - (lo - .5) * step
        if step <= 0 or any(not math.isclose(origin + (i-.5)*step, c, abs_tol=1e-8)
                            for i, c in centers.items()):
            return None
        axes.append([origin + i * step for i in range(n + 1)])
    return axes


def checked_axes(axes):
    if axes is None:
        return None
    if len(axes) != 3 or any(len(a) < 2 or not all(map(math.isfinite, a)) or
                             any(b <= c for c, b in zip(a, a[1:])) for a in axes):
        raise ValueError('网格边界无效，请重新读取 statepoint。')
    return axes


class Dataset:
    def __init__(self, path, work):
        path = Path(path).resolve()
        self.inputs = {path}
        if path.is_dir() or path.name in ('solver-results.json','d1s-responses.csv','d1s-time-factors.json','run-manifest.json'):
            from viewer_d1s import corrected_rows, tally_metadata, time_catalog
            folder = path if path.is_dir() else path.parent
            csv_path = folder / 'd1s-responses.csv'
            if not csv_path.is_file():
                raise ValueError('此目录缺少 d1s-responses.csv，无法读取各时刻的修正响应。')
            self.inputs.add(csv_path)
            definitions = tally_metadata(folder)
            times = {}
            self.meta = dict(workflow='D1S', responseFile=str(csv_path))
            self.db = sqlite3.connect(work / 'viewer.sqlite')
            try:
                self._index(self.meta, [], folder, definitions, {}, corrected_rows(csv_path, times))
                if not times:
                    raise ValueError('D1S 响应表没有数据行。')
                self.meta['times'] = time_catalog(folder, times)
                self.meta['tallies'] = [definitions[i] for i in dict.fromkeys(f['tally'] for f in self.fields)]
                self.meta['totalRows'] = sum(f['count'] for f in self.fields)
                for f in self.fields:
                    f['timeSeconds'] = times[f['timeIndex']]
            except BaseException:
                self.db.close()
                raise
            return
        if path.suffix.lower() in ('.h5','.hdf5'):
            from neutronics_results import inspect_statepoint
            project = next((d / 'project.json' for d in path.parents if (d / 'project.json').is_file()), None)
            report = inspect_statepoint(path, work, project, auto_vtk=False)
            folder = work
        else:
            with path.open(encoding='utf-8-sig') as stream:
                report = json.load(stream)
            folder = path.parent
            self.inputs.add((folder / 'tally-results.csv').resolve())
        preview = report.pop('rows', None)
        if not isinstance(preview, list) or not isinstance(report.get('tallies'), list):
            raise ValueError('请选择 Studio 的 results.json 或 OpenMC statepoint 文件。')
        self.meta = report
        tallies = {int(t['id']): t for t in report['tallies']}
        samples = {}
        for row in preview:
            center = row.get('meshPoint')
            if center and len(center) == 3:
                ijk, _ = spatial_bin(row['bin'])
                sample = samples.setdefault(int(row['tallyId']), [{}, {}, {}])
                for axis, i, c in zip(sample, ijk, center):
                    axis[i] = c
        self.db = sqlite3.connect(work / 'viewer.sqlite')
        try:
            self._index(report, preview, folder, tallies, samples)
        except BaseException:
            self.db.close()
            raise

    def _index(self, report, preview, folder, tallies, samples, corrected=None):
        self.db.execute('create table bins(field integer,x integer,y integer,z integer,eng real,raw real,data text)')
        self.fields = []
        by_key = {}
        total = int(report.get('totalRows', len(preview)))
        with contextlib.ExitStack() as stack:
            rows = corrected if corrected is not None else preview
            if corrected is None and total != len(preview):
                csv_path = folder / 'tally-results.csv'
                if not csv_path.is_file():
                    raise ValueError(f'报告只有 {len(preview)}/{total} 行，请将同次运行的 tally-results.csv 与 results.json 放在一起，或打开 statepoint。')
                rows = csv.DictReader(stack.enter_context(csv_path.open(encoding='utf-8-sig', newline='')))
            def records():
                for position, row in enumerate(rows):
                    ident = int(row['tallyId'])
                    if rows is not preview and position < len(preview):
                        old = preview[position]
                        if (ident != int(old['tallyId']) or
                            any(row[k] != old[k] for k in ('score','nuclide','unit','bin')) or
                            any(float(row[k]) != old[k] for k in ('mean','value')) or
                            (float(row['valueStd']) if row.get('valueStd') else None) != old.get('valueStd')):
                            raise ValueError('CSV 与 results.json 的预览数据不匹配，请使用同次运行的两个文件。')
                    xyz, others = spatial_bin(row['bin'])
                    key = (ident, row['score'], row['nuclide'], others, row['unit'], row.get('timeIndex'))
                    field = by_key.get(key)
                    if field is None:
                        if corrected is not None:
                            tallies.setdefault(ident, dict(id=ident))
                        field = dict(id=len(self.fields), tally=ident, name=tallies[ident].get('name',''),
                                     score=key[1], nuclide=key[2], group=others, unit=key[4], count=0, dims=[0,0,0])
                        if corrected is not None:
                            field['timeIndex'] = row['timeIndex']
                        self.fields.append(field)
                        by_key[key] = field
                    for i, val in enumerate(xyz):
                        field['dims'][i] = max(val, field['dims'][i])
                    field['count'] += 1
                    entry = {k: float(row[k]) if row.get(k) not in (None, '') else None for k in NUMERIC}
                    if 'valueStdTransport' not in row:
                        entry['valueStdTransport'] = entry['valueStd']
                    if 'valueRelativeError' not in row and entry['valueStd'] is not None and entry['value']:
                        entry['valueRelativeError'] = entry['valueStd'] / abs(entry['value'])
                    if entry['value'] is None or (corrected is None and entry['mean'] is None):
                        raise ValueError('响应表缺少工程量或原始均值。')
                    if any(v is not None and not math.isfinite(v) for v in entry.values()):
                        raise ValueError('响应表存在非有限数值。')
                    entry.update(bin=row['bin'], quality=row.get('quality'), cellId=int(row.get('cellId') or 0))
                    yield (field['id'], *xyz, entry['value'], entry['mean'], json.dumps(entry, separators=(',', ':')))
            self.db.executemany('insert into bins values(?,?,?,?,?,?,?)', records())
        if corrected is None and sum(f['count'] for f in self.fields) != total:
            raise ValueError('完整 CSV 的行数与报告不符，请使用同次运行的文件。')
        self.db.execute('create index spatial on bins(field,z,y,x)')
        self.db.commit()
        for f in self.fields:
            tally = tallies[f['tally']]
            axes = tally.get('meshAxesCm')
            if 'meshAxesCm' not in tally and f['tally'] in samples:
                axes = old_axes(samples[f['tally']], f['dims'])
                if axes:
                    f['localFrame'] = True
            f['axes'] = checked_axes(axes)
            if axes:
                dims = [len(a)-1 for a in axes]
                unique = self.db.execute('select count(*) from (select distinct x,y,z from bins where field=?)', (f['id'],)).fetchone()[0]
                mins = self.db.execute('select min(x),min(y),min(z) from bins where field=?',(f['id'],)).fetchone()
                if f['dims'] != dims or mins != (1,1,1) or unique != math.prod(dims) or unique != f['count']:
                    raise ValueError('网格数据不完整或有重复单元，请核对报告与 CSV。')

    def selection(self, request):
        field = int(request['field'])
        if not 0 <= field < len(self.fields):
            raise ValueError('响应不存在')
        f = self.fields[field]
        mode = request.get('mode', 'value')
        if mode not in ('value','mean','divide','multiply'):
            raise ValueError('未知归一化方式')
        if mode == 'mean' and 'timeIndex' in f:
            raise ValueError('D1S 响应表仅含时间修正后的结果。原始 tally 请打开 statepoint。')
        ref = float(request.get('reference', 1.))
        if not math.isfinite(ref) or (mode == 'divide' and ref <= 0):
            raise ValueError('归一化参考值必须是有限正数。')
        factor = 1/ref if mode == 'divide' else ref if mode == 'multiply' else 1.
        unit = '1' if mode == 'divide' else 'OpenMC/source' if mode == 'mean' else f['unit']
        plane = request.get('plane', 'XY')
        axis = {'XY':2, 'XZ':1, 'YZ':0}[plane]
        layer = int(request.get('layer',1))
        if f['axes'] and not 1 <= layer <= f['dims'][axis]:
            raise ValueError('切片超出网格范围')
        return f, mode, factor, unit, axis, layer

    def selection_sql(self, f, mode, factor, req, axis=None, layer=1):
        sql = ' from bins where field=?'
        args = [f['id']]
        if axis is not None:
            sql += ' and ' + 'xyz'[axis] + '=?'
            args.append(layer)
        limits = req.get('threshold')
        if limits is not None:
            if not isinstance(limits,list) or len(limits)!=2:
                raise ValueError('阈值需要上下限。')
            low, high = [None if v in (None,'') else float(v) for v in limits]
            if any(v is not None and not math.isfinite(v) for v in (low,high)) or (
                    low is not None and high is not None and low>high):
                raise ValueError('阈值必须是有限数，且下限不能大于上限。')
            column='raw' if mode=='mean' else 'eng'
            for bound,op in ((low,'>='),(high,'<=')):
                if bound is not None:
                    sql += f' and ({column} * ?) {op} ?'
                    args.extend((factor,bound))
        return sql,args

    def records(self, selection, page=None):
        sql,args=selection
        sql = 'select x,y,z,data' + sql + ' order by z,y,x,rowid'
        if page is not None:
            sql += ' limit 250 offset ?'
            args = [*args,max(0,page)*250]
        for x,y,z,raw in self.db.execute(sql,args):
            yield (x,y,z),json.loads(raw)

    def grid_file(self, f, mode, factor, directory):
        column = 'raw' if mode=='mean' else 'eng'
        rows=self.db.execute(f'select {column} from bins where field=? order by z,y,x,rowid',(f['id'],))
        with tempfile.NamedTemporaryFile(dir=directory,prefix='field-',suffix='.f64',delete=False) as out:
            try:
                while batch := rows.fetchmany(8192):
                    values=array('d',(row[0]*factor for row in batch))
                    if not all(map(math.isfinite,values)):
                        raise ValueError('处理后的数据超出数值范围。')
                    if sys.byteorder!='little':
                        values.byteswap()
                    out.write(values.tobytes())
            except Exception:
                out.close()
                Path(out.name).unlink(missing_ok=True)
                raise
        return Path(out.name).name

    @staticmethod
    def transform(row, mode, factor):
        if mode == 'mean':
            row.update(value=row['mean'], valueStd=row['std'], valueStdTransport=row['std'],
                       valueStdVolume=None, valueRelativeError=row['relativeError'])
        else:
            row['value'] *= factor
            for name in ('valueStd','valueStdTransport','valueStdVolume'):
                if row[name] is not None:
                    row[name] *= abs(factor)
            if not row['value']:
                row['valueRelativeError'] = None
        return row

    def query(self, req):
        f, mode, factor, unit, axis, layer = self.selection(req)
        cut = bool(f['axes'] and req.get('slice'))
        selection=self.selection_sql(f,mode,factor,req,axis if cut else None,layer)
        sql,args=selection
        count=self.db.execute('select count(*)'+sql,args).fetchone()[0]
        page=min(max(0,int(req.get('page',0))), max(0,(count-1)//250))
        rows=[self.transform(r,mode,factor) for _,r in self.records(selection,page)]
        pixels=[]
        if f['axes'] and req.get('pixels',True):
            plane_selection=self.selection_sql(f,mode,factor,{},axis,layer)
            pixels=[self.transform(r,mode,factor)['value'] for _,r in self.records(plane_selection)]
        return dict(unit=unit,rows=rows,pixels=pixels,page=page,count=count)

    def export(self, req):
        f, mode, factor, unit, axis, layer = self.selection(req)
        path = Path(req['output'])
        if path.resolve() in self.inputs:
            raise ValueError('请选择新的导出文件名，当前结果集仍在使用这个文件。')
        cut = bool(f['axes'] and req.get('slice'))
        selection=self.selection_sql(f,mode,factor,req,axis if cut else None,layer)
        sql,args=selection
        count=self.db.execute('select count(*)'+sql,args).fetchone()[0]
        if not count:
            raise ValueError('当前范围没有可导出的单元。')
        kind = path.suffix.lower()
        if kind not in ('.vtk','.csv'):
            raise ValueError('请选择 .vtk 或 .csv 扩展名。')
        # Commit only a fully written file, including on WSL-mounted Windows drives.
        fd, tmp = tempfile.mkstemp(dir=path.parent, prefix='.openmc-', suffix='.tmp')
        os.close(fd)
        try:
            if kind == '.csv':
                with open(tmp,'w',encoding='utf-8-sig',newline='') as out:
                    cols = ['tallyId','score','nuclide','unit','bin','value','valueStd','valueStdTransport',
                            'valueStdVolume','valueRelativeError','mean','std','relativeError','quality',
                            'cellId','volumeCm3','volumeStdCm3','mode','factor']
                    time = dict(timeIndex=f['timeIndex'],time_s=f['timeSeconds']) if 'timeIndex' in f else {}
                    w = csv.DictWriter(out,fieldnames=[*time,*cols])
                    w.writeheader()
                    for _, r in self.records(selection):
                        w.writerow(dict(self.transform(r,mode,factor), tallyId=f['tally'],score=f['score'],
                                        nuclide=f['nuclide'],unit=unit,mode=mode,factor=factor,**time))
            else:
                axes = list(f['axes'] or [])
                if cut:
                    edges = axes[axis]
                    axes[axis] = [(edges[layer-1]+edges[layer]) / 2]
                with open(tmp,'wb') as out:
                    def line(s):
                        out.write((s+'\n').encode('ascii','replace'))
                    line('# vtk DataFile Version 3.0')
                    frame = 'mesh-local' if f.get('localFrame') else 'model'
                    coordinates = frame + ' cm' if axes else 'X=bin ordinal (1-based), no spatial coordinates'
                    time = f"D1S step {f['timeIndex']} t={f['timeSeconds']:.16g} s | " if 'timeIndex' in f else ''
                    line(f"{time}OpenMC tally {f['tally']} {f['score']} {f['nuclide']} {f['group']} | {unit} | {mode} x{factor:.12g} | {coordinates}"[:250])
                    line('BINARY')
                    keys = ['value','valueStd','valueStdTransport','valueStdVolume','mean','std']
                    strings = []
                    if axes and req.get('threshold') is not None:
                        n=count
                        indices=self.db.execute('select x,y,z'+sql+' order by z,y,x,rowid',args)
                        write_selected_cells(out,line,axes,indices,n,axis if cut else None)
                        line(f'CELL_DATA {n}')
                    elif axes:
                        line('DATASET RECTILINEAR_GRID')
                        line('DIMENSIONS '+' '.join(str(len(a)) for a in axes))
                        for a, name in zip(axes,'XYZ'):
                            line(f'{name}_COORDINATES {len(a)} double')
                            out.write(struct.pack(f'>{len(a)}d',*a))
                            line('')
                        n = math.prod(max(1,len(a)-1) for a in axes)
                        line(f'CELL_DATA {n}')
                    else:
                        n = count
                        strings = ['bin','unit','quality']
                        keys += ['cellId','valueRelativeError','volumeCm3','volumeStdCm3'] + strings
                        # ParaView's default .vtk reader expects a vtkDataSet. Each
                        # vertex identifies one table row, independently of CAD.
                        line('DATASET POLYDATA')
                        line(f'POINTS {n} double')
                        for i in range(n):
                            out.write(struct.pack('>3d',i+1,0,0))
                        line('')
                        line(f'VERTICES {n} {2*n}')
                        for i in range(n):
                            out.write(struct.pack('>2i',1,i))
                        line('')
                        line(f'POINT_DATA {n}')
                        line(f'FIELD FieldData {len(keys)}')
                    # One ordered database read; VTK stores each output array contiguously.
                    with contextlib.ExitStack() as stack:
                        streams = [stack.enter_context(tempfile.TemporaryFile()) for _ in keys]
                        for _, raw in self.records(selection):
                            row = self.transform(raw,mode,factor)
                            row['unit'] = unit
                            for k, stream in zip(keys,streams):
                                v = row[k]
                                if k in strings:
                                    encoded = (v or '').encode('utf-8')
                                    # VTK legacy strings accept a big-endian 64-bit length (tag bits 00).
                                    stream.write(struct.pack('>Q',len(encoded)) + encoded)
                                else:
                                    stream.write(struct.pack('>d',math.nan if v is None else v))
                        for k, stream in zip(keys,streams):
                            if axes:
                                line(f'SCALARS {k} double 1')
                                line('LOOKUP_TABLE default')
                            else:
                                dtype = 'string' if k in strings else 'double'
                                line(f'{k} 1 {n} {dtype}')
                            stream.seek(0)
                            shutil.copyfileobj(stream,out)
                            line('')
            os.replace(tmp,path)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)
        return dict(exported=str(path))


def write_selected_cells(out,line,axes,indices,count,cut_axis):
    # VTK hexahedra/quads in physical mesh coordinates. A slice has one fixed coordinate.
    corners=((0,0,0),(1,0,0),(1,1,0),(0,1,0),(0,0,1),(1,0,1),(1,1,1),(0,1,1))
    if cut_axis is not None:
        ab=[a for a in range(3) if a!=cut_axis]
        corners=[tuple((u if a==ab[0] else v if a==ab[1] else 0) for a in range(3))
                 for u,v in ((0,0),(1,0),(1,1),(0,1))]
    size=len(corners)
    if count*size>2147483647:
        raise ValueError('所选单元超过 legacy VTK 索引范围。')
    line('DATASET UNSTRUCTURED_GRID')
    line(f'POINTS {count*size} double')
    for xyz in indices:
        for corner in corners:
            out.write(struct.pack('>3d',*(axes[a][0 if a==cut_axis else xyz[a]-1+corner[a]] for a in range(3))))
    line('')
    line(f'CELLS {count} {count*(size+1)}')
    for i in range(count):
        out.write(struct.pack(f'>{size+1}i',size,*range(size*i,size*(i+1))))
    line('')
    line(f'CELL_TYPES {count}')
    code=struct.pack('>i',9 if cut_axis is not None else 12)
    for i in range(0,count,8192):
        out.write(code*min(8192,count-i))
    line('')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('file')
    p.add_argument('--grid-dir',type=Path)
    args = p.parse_args()
    def send(obj):
        print(json.dumps(obj,ensure_ascii=True,allow_nan=False),flush=True)
    with tempfile.TemporaryDirectory(prefix='openmc-view-') as tmp:
        raw=None
        data=None
        try:
            if Path(args.file).suffix.lower() in ('.h5','.hdf5','.out','.txt','.log'):
                from viewer_raw import RawOutput
                raw=RawOutput(args.file)
                send(dict(kind='rawOpen',filetype=raw.filetype,page=raw.page({})))
            if raw is None or raw.filetype=='statepoint':
                try:
                    with contextlib.redirect_stdout(sys.stderr):
                        data=Dataset(args.file,Path(tmp))
                    send(dict(kind='catalog',fields=data.fields,metadata=data.meta))
                except Exception as exc:
                    if raw is None:
                        raise
                    send(dict(kind='rawOnly',error=str(exc)))
            for line in sys.stdin:
                request=json.loads(line)
                try:
                    action=request['action']
                    if action=='raw' and raw:
                        result=raw.page(request)
                    elif action=='export' and data:
                        result=data.export(request)
                    elif action=='query' and data:
                        result=data.query(request)
                        if request.get('grid') and args.grid_dir:
                            f,mode,factor,_,_,_=data.selection(request)
                            if f['axes']:
                                result['gridFile']=data.grid_file(f,mode,factor,args.grid_dir)
                    else:
                        raise ValueError('当前文件不支持该操作。')
                    send(dict(kind=action,seq=request['seq'],**result))
                except Exception as exc:
                    send(dict(kind='error',action=request.get('action'),seq=request.get('seq'),error=str(exc)))
        finally:
            if data:
                data.db.close()
            if raw:
                raw.close()


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        print(str(exc), file=sys.stderr,flush=True)
        sys.exit(1)

