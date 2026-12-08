"""Run real GEOUNED / cad_to_dagmc exporters in an isolated worker."""
import contextlib,json,logging,pathlib,sys,traceback,re
from unittest.mock import patch

class OutputValidationError(ValueError):
    """The generated transport model cannot be read or mapped back to its CAD inputs."""

@contextlib.contextmanager
def converting_body(body, stage):
    try:
        yield
    except (Exception, SystemExit) as error:
        error.studio_body_issues = [(body, stage)]
        raise

def load_geouned_steps(geo, rows):
    from geouned.GEOUNED.loadfile import load_step
    load_cad = load_step.load_cad
    filenames = [body['step'] for body in rows]
    by_step = {}
    for filename, body in zip(filenames, rows):
        by_step[filename] = None if filename in by_step else body

    def read_step(filename, *args, **kwargs):
        body = by_step.get(filename)
        if body is None:
            return load_cad(filename, *args, **kwargs)
        with converting_body(body, 'GEOUNED 读取 STEP'):
            return load_cad(filename, *args, **kwargs)

    # Keep GEOUNED's assembly-wide numbering and joining. Each actual reader
    # call identifies its input even when the library stops with SystemExit.
    with patch.object(load_step, 'load_cad', read_step):
        geo.load_step_file(filename=filenames)

class ConverterOutput:
    def __init__(self,stream):
        self.stream=stream
        self.tail=''

    def write(self,value):
        self.tail=(self.tail+value)[-800:]
        return self.stream.write(value)

    def flush(self):
        self.stream.flush()

    def __getattr__(self,key):
        return getattr(self.stream,key)


def export(request):
    folder=pathlib.Path(request['output']);folder.mkdir(parents=True,exist_ok=True)
    rows=request['bodies'];fmt=request.get('format','openmc_xml')
    if not rows:raise ValueError('No CAD bodies to export')
    mapping=[]; converted=[]; warnings=[]
    if fmt in ('openmc_xml','openmc_py'):
        sys.path.insert(0,request['vendor'])
        import FreeCAD  # Load before GEOUNED / Part.
        import geouned
        import Part
        import xml.etree.ElementTree as ET
        geo=geouned.CadToCsg(settings=geouned.Settings(voidGen=False,outPath=str(folder)))
        load_geouned_steps(geo, rows)
        loaded_count=len(geo.meta_list)
        geo.start()
        suspicious=folder/'suspicious_solids'
        if suspicious.is_dir() and any(suspicious.iterdir()):
            warnings.append('GEOUNED 报告可疑分解，请复核转换后的几何。')
        cells=[m for m in geo.meta_list if m.Definition is not None and m.__id__ is not None and not m.NullCell]
        if len(rows)==1:
            owners=[rows[0]]*loaded_count
        else:
            owners=[]
            for body in rows:
                count=len(Part.read(body['step']).Solids)
                if not count:raise OutputValidationError('STEP does not contain a solid for '+body['label'])
                owners.extend([body]*count)
        if len(cells)!=len(owners):raise OutputValidationError('GEOUNED solid count changed; cannot establish material/cell mapping')
        next_id=max(b['cellId'] for b in rows)+1; occupied=set()
        for cell,body in zip(cells,owners):
            cid=body['cellId']
            if cid in occupied:cid=next_id;next_id+=1
            occupied.add(cid);cell.label=cid
            mid=int(body.get('material',0));material=next((m for m in request.get('materials',[]) if m['id']==mid),{})
            rho=abs(float(material.get('density',1.) or 1.))
            cell.set_material(mid,rho=-rho)
            cell.set_comments(body['label'])
            mapping.append(dict(bodyId=body['id'],sourceCellId=body['cellId'],exportedCellId=cid,materialId=body.get('material',0)))
        formats=('openmc_xml',) if fmt=='openmc_xml' else ('openmc_xml','openmc_py')
        geo.export_csg(geometryName=str(folder/'geometry'),outFormat=formats,cellSummaryFile=True)
        root=ET.parse(folder/'geometry.xml').getroot();surfaces=[dict(e.attrib) for e in root.findall('surface')]
        regions={int(e.attrib['id']):e.attrib['region'] for e in root.findall('cell')}
        for body in rows:
            expressions=[regions[m['exportedCellId']] for m in mapping if m['bodyId']==body['id']]
            if not expressions:raise OutputValidationError('GEOUNED omitted body '+body['label'])
            used={abs(int(n)) for expression in expressions for n in re.findall(r'[+-]?\d+',expression)}
            converted.append(dict(id=body['id'],csg=dict(kind='GEOUNED',surfaces=[s for s in surfaces if int(s['id']) in used],regions=expressions,position=[0,0,0],rotation=[0,0,0,1])))
        engine='GEOUNED'
    elif fmt=='dagmc_h5m':
        from cad_to_dagmc import CadToDagmc,__version__
        import cad_to_dagmc.core as core
        from dagmc_adapter import configure, track_imprint_failure
        model=CadToDagmc(); materials={m['id']:m for m in request['materials']};owners={}
        configure(core,owners,mapping)
        for index,body in enumerate(rows,1):
            mid=int(body.get('material',0))
            with converting_body(body, 'cad_to_dagmc 读取 STEP 和材料'):
                if mid and mid not in materials:raise ValueError('Material not loaded: '+str(mid))
                tag='omcps_m'+str(mid) if mid else 'Vacuum'
                token='__omcps_'+str(index);owners[token]=(body,tag)
                count=model.add_stp_file(filename=body['step'],scale_factor=0.1,material_tags=None)
                if not count:raise OutputValidationError('cad_to_dagmc imported no solid for '+body['label'])
                model.material_tags.extend([token]*count)
        minimum=float(request.get('minMeshSize',0.1));maximum=float(request.get('maxMeshSize',1.))
        if not 0<minimum<=maximum:raise ValueError('Invalid H5M mesh sizes (cm)')
        with track_imprint_failure(core, model, owners):
            model.export_dagmc_h5m_file(filename=str(folder/'geometry.h5m'),min_mesh_size=minimum,max_mesh_size=maximum,meshing_backend='gmsh',h5m_backend='h5py')
        import h5py
        with h5py.File(folder/'geometry.h5m','r') as mesh:
            if 'tstt' not in mesh:raise OutputValidationError('Export did not produce a MOAB H5M file')
        engine='cad_to_dagmc '+__version__
    else:raise ValueError('Unknown CAD export format '+fmt)
    required = ['geometry.h5m'] if fmt == 'dagmc_h5m' else ['geometry.xml'] + (['geometry.py'] if fmt == 'openmc_py' else [])
    for name in required:
        artifact = folder / name
        if not artifact.is_file() or artifact.stat().st_size == 0:
            raise OutputValidationError('Converter did not generate required artifact: ' + name)
    if fmt == 'openmc_py':
        import ast
        ast.parse((folder / 'geometry.py').read_text(encoding='utf-8'))
    return dict(state='exported',format=fmt,engine=engine,warnings=warnings,units='cm',mapping=mapping,bodies=converted,materialNames={str(m['id']):m.get('name','') for m in request.get('materials',[])},
                geometryOnly=True,requiresDagmcKernel=fmt=='dagmc_h5m',
                note='GEOUNED geometry.py material placeholders are geometry-only. Use the complete project model.py for actual material/source/tally definitions.')

def convert(request):
    output=ConverterOutput(sys.stdout)
    try:
        with contextlib.redirect_stdout(output):
            return export(request)
    except (Exception, SystemExit) as error:
        traceback.print_exc()
        message=str(error) or type(error).__name__
        result=dict(state='failed',format=request.get('format','openmc_xml'))
        if isinstance(error,SystemExit):
            lines=output.tail.strip().splitlines()
            detail=lines[-1].strip() if lines else ''
            message='转换器主动退出'+('：'+detail if detail else '，详见转换日志')
            result['converterExitCode']=error.code
        if isinstance(error,OutputValidationError):
            origin='output_validation'
        elif isinstance(error,ImportError):
            origin='environment'
        else:
            origin='converter'
        result.update(failureOrigin=origin,error=message)
        result['failedBodies']=[
            dict(id=body['id'],cellId=body['cellId'],label=body['label'],state='failed',
                 failureOrigin=origin,reason=stage+' · '+message,advice='双击定位对应实体')
            for body,stage in getattr(error,'studio_body_issues',[])
        ]
        return result

if __name__=='__main__':
    request=json.loads(pathlib.Path(sys.argv[1]).read_text(encoding='utf-8'))
    try:result=convert(request)
    finally:logging.shutdown()
    pathlib.Path(sys.argv[2]).write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    sys.exit(0 if result['state']=='exported' else 1)
