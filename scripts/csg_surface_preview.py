"""Adapter for the user's existing OpenMCGeometryStudio boundary-v3 engine."""
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import traceback
import xml.etree.ElementTree as ET
import zlib

engine = Path(__file__).parent/'csg_engine'
if not engine.exists():
    engine = Path(__file__).resolve().parent.parent/'third_party/csg_engine'
sys.path.insert(0, str(engine))

import numpy as np
from core import Geometry
from scene_cache import cached_build, fingerprint, VERSION
from vtkmodules.util.numpy_support import vtk_to_numpy
from vtkmodules.vtkFiltersCore import vtkCleanPolyData


def canonical(xml):
    return ET.canonicalize(xml, strip_text=True)


def build(request, output):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    xml = request['geometryXml']
    model = Geometry.from_xml(xml.encode('utf-8'))
    signature = canonical(xml)
    source_match = None
    # Qt reformats attributes and indentation. Reuse an original-source cache
    # only after comparing every XML node/attribute/text against the current XML.
    for name in request.get('sourceCandidates', []):
        try:
            raw = Path(name).read_bytes()
            candidate = Geometry.from_xml(raw, str(Path(name).resolve()))
            if canonical(raw.decode('utf-8-sig')) == signature:
                model = candidate
                source_match = str(Path(name).resolve())
                break
        except (OSError, ValueError, ET.ParseError):
            continue
    universes = {int(c.get('universe', 0)) for c in model.cells.values()}
    filled = {int(c['fill']) for c in model.cells.values() if 'fill' in c}
    roots = universes-filled
    if len(roots) != 1:
        raise ValueError('CSG root Universe is ambiguous')
    universe = next(iter(roots))
    resolution = int(request.get('resolution', 64))
    if not 16 <= resolution <= 192:
        raise ValueError('Surface tessellation resolution must be 16..192')
    def progress(n, total):
        if n % 50 == 0 or n == total:
            print(f'逐曲面CSG重建 / 缓存加载：{n}/{total}', flush=True)
    print(f'复用 OpenMCGeometryStudio {VERSION}，曲面精度 {resolution}', flush=True)
    cache_root = Path(os.environ.get('LOCALAPPDATA', Path.home()))/'OpenMCGeometryStudio'/'cache'/f'{fingerprint(model)}-{universe}-{resolution}-0-{VERSION}'
    # A matching older engine cache is optional. New results belong to this
    # application's engine cache and do not require the old viewer installation.
    previous_appdata = os.environ.get('LOCALAPPDATA')
    if request.get('cacheDirectory') and not (cache_root/'report.json').exists():
        os.environ['LOCALAPPDATA'] = request['cacheDirectory']
        cache_root = Path(request['cacheDirectory'])/'OpenMCGeometryStudio'/'cache'/f'{fingerprint(model)}-{universe}-{resolution}-0-{VERSION}'
    cache_reused = (cache_root/'report.json').exists()
    try:
        scene, report = cached_build(model, universe=universe, resolution=resolution, progress=progress)
    finally:
        if previous_appdata is None:
            os.environ.pop('LOCALAPPDATA', None)
        else:
            os.environ['LOCALAPPDATA'] = previous_appdata
    if report.get('unsupported'):
        raise ValueError('Unsupported geometry: '+json.dumps(report['unsupported'], ensure_ascii=False))
    if not scene:
        raise ValueError('No CSG surfaces reconstructed')
    # Preserve all existing triangles; clean only coincident unused/duplicate
    # points. Do not decimate thin walls, split instances, or change CSG inputs.
    path = output/'surface-display.mesh'
    compressor = zlib.compressobj(6)
    uncompressed = 0
    groups = []
    low, high = np.full(3, np.inf), np.full(3, -np.inf)
    with path.open('wb') as f:
        f.write(b'\0'*4)
        def write(data):
            nonlocal uncompressed
            uncompressed += len(data)
            if uncompressed > 1024*1024*1024:
                raise ValueError('Display mesh exceeds 1 GiB; reduce surface resolution')
            f.write(compressor.compress(data))
        write(struct.pack('<8sI', b'CSGMESH1', len(scene)))
        for index, (instance, poly) in enumerate(scene):
            clean = vtkCleanPolyData()
            clean.SetInputData(poly)
            clean.SetTolerance(0.0)
            clean.PointMergingOn()
            clean.Update()
            result = clean.GetOutput()
            if result.GetNumberOfPolys() != poly.GetNumberOfPolys():
                result = poly
            points = np.asarray(vtk_to_numpy(result.GetPoints().GetData()), dtype='<f4')*10
            connectivity = vtk_to_numpy(result.GetPolys().GetConnectivityArray())
            offsets = vtk_to_numpy(result.GetPolys().GetOffsetsArray())
            if not np.all(np.diff(offsets) == 3):
                raise ValueError('Non-triangular boundary mesh')
            triangles = np.asarray(connectivity.reshape(-1, 3), dtype='<i4')
            if len(triangles) != poly.GetNumberOfCells():
                raise ValueError('Point cleanup changed the triangle inventory')
            low = np.minimum(low, points.min(0))
            high = np.maximum(high, points.max(0))
            material = int(instance.material)
            write(struct.pack('<iiII', instance.cell, material, len(points), len(triangles)))
            write(points.tobytes())
            write(triangles.tobytes())
            groups.append(dict(cellId=instance.cell, material=material, instanceKey=instance.key,
                               path=list(instance.path), nodes=len(points), triangles=len(triangles)))
            if index % 100 == 0:
                print(f'接入原生视窗网格：{index+1}/{len(scene)}', flush=True)
        f.write(compressor.flush())
        f.seek(0)
        f.write(struct.pack('>I', uncompressed))
    # Keep the full reconstruction/audit report. A proven empty region is not a
    # missing mesh; unresolved regions must stay visible as unresolved in the UI.
    audit = {k:v for k,v in report.items() if k not in ('meshes', 'materials')}
    return dict(ok=True, engine=VERSION, format='CSGMESH1', payloadFile=str(path.resolve()),
                geometrySha256=request.get('geometryCacheKey') or hashlib.sha256(xml.encode()).hexdigest(),
                rawGeometrySha256=hashlib.sha256(xml.encode()).hexdigest(),
                semanticSha256=hashlib.sha256(signature.encode()).hexdigest(),
                engineFingerprint=fingerprint(model), verifiedSource=source_match,
                cacheReused=cache_reused, originalCacheRoot=str(cache_root),
                payloadSha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                groups=groups, sampledCells=len({g['cellId'] for g in groups}),
                renderedInstances=len(scene), totalCells=len(model.cells),
                triangles=sum(g['triangles'] for g in groups), resolution=resolution, rootUniverse=universe,
                bounds_mm=np.r_[low, high].tolist(), reconstruction=audit,
                unresolvedCount=len(report.get('unresolved_instances', [])),
                provenEmptyCount=len(report.get('proven_empty_instances', [])),
                uncompressedBytes=uncompressed,
                mode='surface-first CSG display; original boundary-v3 engine; not editable BRep')


if __name__ == '__main__':
    try:
        result = build(json.loads(Path(sys.argv[1]).read_text(encoding='utf-8')), sys.argv[2])
    except Exception as error:
        traceback.print_exc()
        result = dict(ok=False, error=str(error))
    Path(sys.argv[3]).write_text(json.dumps(result, ensure_ascii=False), encoding='utf-8')
