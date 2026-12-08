"""Nuclear-data preparation and OpenMC diagnostic file inspection."""
from pathlib import Path
import os
import re
import xml.etree.ElementTree as ET

from runtime_support import write_json


def build_library(options):
    import openmc.data as data
    files=[Path(item).resolve() for item in options.get('files',[])]
    if not files or any(not path.is_file() for path in files):
        raise ValueError('请选择可读取的核数据文件')
    folder=Path('nuclear-data').resolve()
    folder.mkdir(exist_ok=True)
    library=data.DataLibrary()
    kind=options.get('format','hdf5')
    if kind=='hdf5':
        for path in files:
            library.register_file(path)
    else:
        readers={'ace-neutron':data.IncidentNeutron.from_ace,'ace-thermal':data.ThermalScattering.from_ace,
                 'ace-photon':data.IncidentPhoton.from_ace,'endf-photon':data.IncidentPhoton.from_endf,
                 'endf-thermal':data.ThermalScattering.from_njoy,'endf-neutron':data.IncidentNeutron.from_njoy}
        if kind not in readers:
            raise ValueError('未知的核数据格式')
        generated={}
        for path in files:
            kwargs={}
            if kind in ('endf-thermal','endf-neutron'):
                import shutil
                if not shutil.which('njoy'):
                    raise ValueError('当前运行环境找不到 NJOY，请选择装有 njoy 的环境。')
                kwargs['temperatures']=[float(options.get('temperatureK',293.6))]
            companion=options.get('companion')
            if kind=='endf-thermal':
                if not companion or not Path(companion).is_file():raise ValueError('热散射 ENDF 需要配套中子评价文件')
                item=readers[kind](companion,str(path),**kwargs)
            elif kind=='endf-photon':item=readers[kind](str(path),companion or None)
            else:item=readers[kind](str(path),**kwargs)
            if item.name in generated:
                if kind not in ('ace-neutron','ace-thermal'):
                    raise ValueError('多个输入文件重复定义 '+item.name)
                generated[item.name].add_temperature_from_ace(str(path))
            else:
                generated[item.name]=item
        for name,item in generated.items():
            path=folder/(name+'.h5')
            item.export_to_hdf5(path,mode='w')
            library.register_file(path)
    used=set()
    for record in library:
        for material in record['materials']:
            key=(record['type'],material)
            if key in used:
                raise ValueError(f'同一数据类型重复定义 {material}，请选择一个评价库')
            used.add(key)
    index=folder/'cross_sections.xml'
    library.export_to_xml(index)
    return dict(index=str(index.relative_to(Path.cwd())),entries=[
        dict(type=row['type'],materials=row['materials'],path=str(row['path'])) for row in library])


def inspect_diagnostics(options, geometry_xml=None):
    import openmc
    findings=[]
    restart=options.get('restartFile')
    log=options.get('logFile')
    if not log and not restart:
        raise ValueError('请选择 OpenMC 运行日志或粒子重启文件')
    if restart:
        from openmc.particle_restart import Particle
        p=Particle(restart)
        row=dict(kind='粒子重启初态',particle=int(p.id),batch=int(p.current_batch),
                 xyz=[float(x) for x in p.xyz],uvw=[float(x) for x in p.uvw],energyEV=float(p.energy))
        root=Path(restart).resolve().parent
        if (root/'model.xml').is_file() or (root/'geometry.xml').is_file():
            previous=Path.cwd()
            try:
                os.chdir(root)
                model=(openmc.Model.from_model_xml('model.xml') if Path('model.xml').exists()
                       else openmc.Model.from_xml())
                matches=[int(x.id) for x in model.geometry.find(p.xyz) if isinstance(x,openmc.Cell)]
                if matches:row['cells']=matches
            except (OSError,ValueError,KeyError,RuntimeError) as exc:
                row['geometryMessage']=str(exc)
            finally:os.chdir(previous)
        findings.append(row)
    if log:
        with Path(log).open(encoding='utf-8',errors='replace') as stream:
            for n,line in enumerate(stream,1):
                if not re.search(r'overlap|could not be located|lost particle|crossed surface',line,re.I):
                    continue
                text=line.strip()
                ids=re.search(r'\bcells?\s+(\d+)(?:\s+(?:and|&)\s+(\d+))?',text,re.I)
                surface=re.search(r'\bsurface\s+(\d+)',text,re.I)
                findings.append(dict(kind='内核日志',line=n,text=text,
                                     cells=[int(s) for s in ids.groups() if s] if ids else [],
                                     surface=int(surface[1]) if surface else None))
    surfaces={row['surface'] for row in findings if row.get('surface') is not None}
    if surfaces and geometry_xml:
        root=ET.fromstring(geometry_xml)
        by_surface={sid:[] for sid in surfaces}
        for cell in root.iter('cell'):
            region_ids={int(s) for s in re.findall(r'\d+',cell.get('region',''))}
            for sid in surfaces.intersection(region_ids):
                by_surface[sid].append(int(cell.attrib['id']))
        for row in findings:
            if row.get('surface') in by_surface:
                row['surfaceCells']=by_surface[row['surface']]
    return dict(findings=findings)


def run_data_task(task,cfg):
    options=cfg.get('dataTools',{})
    if task=='data-library':report=build_library(options)
    elif task=='data-lost':report=inspect_diagnostics(options,cfg.get('geometryXml') if cfg.get('geometryMode')=='xml' else None)
    else:raise ValueError('未知的核数据或诊断任务')
    report['task']=task
    write_json('data-results.json',report)
