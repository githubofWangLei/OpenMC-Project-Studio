import os,json,hashlib
from pathlib import Path
from editing import document
from scene import Instance
import numpy as np
from vtkmodules.vtkIOXML import vtkXMLPolyDataReader,vtkXMLPolyDataWriter
from boundary import build_scene

VERSION='boundary-v3'
def fingerprint(model):return hashlib.sha256(document(model)).hexdigest()
def read_cache(folder,report,progress=None):
    result=[]
    for item in report['meshes']:
        reader=vtkXMLPolyDataReader();reader.SetFileName(str(folder/item['file']));reader.Update()
        p=reader.GetOutput().NewInstance();p.DeepCopy(reader.GetOutput())
        if not p.GetNumberOfCells():raise ValueError('缓存网格无效')
        inst=Instance(item['key'],item['cell'],item['material'],tuple(item['path']),[],np.zeros((2,3)))
        result.append((inst,p))
        if progress:progress(len(result),len(report['meshes']))
    return result,report

def cached_build(model,**kwargs):
    key=fingerprint(model);resolution=kwargs.get('resolution',48);u=kwargs.get('universe',0)
    void=kwargs.get('include_void',False);all_cells=kwargs.get('ids') is None
    root=Path(os.environ.get('LOCALAPPDATA',Path.home()))/'OpenMCGeometryStudio'/'cache'/f'{key}-{u}-{resolution}-{int(void)}-{VERSION}'
    if all_cells and (root/'report.json').exists():
        try:
            report=json.loads((root/'report.json').read_text(encoding='utf-8'))
            if report.get('geometry_fingerprint')==key:return read_cache(root,report,kwargs.get('progress'))
        except (OSError,ValueError,KeyError):pass
    scene,report=build_scene(model,**kwargs)
    if all_cells:
        root.mkdir(parents=True,exist_ok=True);records=[]
        for inst,poly in scene:
            filename=f'instance_{inst.key}.vtp'
            writer=vtkXMLPolyDataWriter();writer.SetFileName(str(root/filename));writer.SetInputData(poly);writer.SetDataModeToBinary();writer.Write()
            records.append(dict(key=inst.key,cell=inst.cell,material=inst.material,path=list(inst.path),file=filename))
        report.update(geometry_fingerprint=key,meshes=records,cache_version=VERSION)
        (root/'report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    return scene,report
