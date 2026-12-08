"""OpenMC Studio generated project driver. All distances in cm, energies in eV."""
import argparse, json, math, os, sys, time
from pathlib import Path
from contextlib import nullcontext
sys.path.insert(0,str(Path(__file__).resolve().parent))
from tally_support import project_materials,build_tallies,validate_references,xml_root
from runtime_support import write_json, status, begin_manifest, finish_manifest, run_subprocess, check_restart

def check(cfg):
    def require(ok, message):
        if not ok: raise ValueError(message)
    require(cfg.get('schema')==1, 'Unsupported .omcp schema')
    require(cfg['particles']>0 and cfg['batches']>0, 'Particles and batches must be positive')
    require(cfg['seed']>0, 'Random seed must be positive')
    require(0<=cfg['inactive']<cfg['batches'], 'Inactive batches must be smaller than batches')
    require(cfg.get('sourceDefinition','basic')!='basic' or cfg['mode']!='eigenvalue' or cfg['particle']=='neutron','Eigenvalue requires neutron source')
    require(cfg['world']>0 and cfg['energy']>0,'World radius and source energy must be positive')
    if cfg['geometryMode']=='csg' and cfg.get('sourceDefinition','basic')=='basic' and cfg.get('sourceResultTools',{}).get('sourceMode') not in ('bank','tokamak','plasmaMesh') and not cfg.get('preserveImportedSource',False):require(sum((v-c)**2 for v,c in zip(cfg['source'],cfg.get('worldCenter',[0,0,0])))<cfg['world']**2,'Source is outside the world sphere')
    materials=cfg['materials']; ids=set()
    for m in materials:
        require(m['id']>0 and m['id'] not in ids,'Duplicate or invalid material ID');ids.add(m['id'])
        if not any(m.get(k) for k in ('xml','mixture','ncrystal')):
            require(m['density']>0,'Material density must be positive')
            require(m['nuclides'],'Empty material composition')
            for n in m['nuclides']: require(n['fraction']>0 and n['type'] in ('nuclide','element'),'Invalid material component')
    if cfg['geometryMode']=='csg':
        require(any(b.get('role')!='profile' for b in cfg['bodies']),'No solid geometry; extrude construction profiles first')
        for b in cfg['bodies']:
            if b.get('role')=='profile':continue
            require('csg' in b,b.get('error','Unsupported CAD geometry'))
            require(b.get('material',0)==0 or b['material'] in ids,b['label']+': material not found')
            bounds=b['bounds']
            farthest=sum(max(abs(bounds[i]-cfg.get('worldCenter',[0,0,0])[i]),abs(bounds[i+3]-cfg.get('worldCenter',[0,0,0])[i]))**2 for i in range(3))**.5
            require(farthest<cfg['world'],b['label']+': world sphere does not enclose bounding box')
    if 'tallies' not in cfg:
        require(all(v>0 for v in cfg['mesh']), 'Invalid tally mesh dimensions')
        require(all(cfg['lower'][i]<cfg['upper'][i] for i in range(3)), 'Invalid tally bounds')
        require(cfg['scores'], 'At least one score required')
    if cfg.get('energyBins'):
        require(len(cfg['energyBins'])>=2 and cfg['energyBins'][0]>=0 and all(a<b for a,b in zip(cfg['energyBins'],cfg['energyBins'][1:])), 'Invalid energy group edges')
    require(all(math.isfinite(v) for v in cfg['source']), 'Non-finite coordinates')
    if cfg['geometryMode']=='xml':require(cfg.get('geometryXml'), 'Original CSG geometry XML missing')

def rotation(q):
    x,y,z,w=q
    return [[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],
            [2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
            [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]]

def region(n, openmc):
    k=n['kind']; d=n.get('dimensions',[])
    if k=='GEOUNED':
        import xml.etree.ElementTree as ET
        surfaces={}
        for attributes in n['surfaces']:
            attributes=dict(attributes);old=int(attributes['id'])
            attributes['id']=str(max(openmc.Surface.used_ids,default=0)+1)
            attributes.pop('boundary',None)
            surfaces[old]=openmc.Surface.from_xml_element(ET.Element('surface',attributes))
        regions=[openmc.Region.from_expression(expr,surfaces) for expr in n['regions']]
        r=regions[0]
        for other in regions[1:]:r=r|other
    elif k=='Part::Box':
        a,b,c=d
        r=+openmc.XPlane(x0=0)&-openmc.XPlane(x0=a)&+openmc.YPlane(y0=0)&-openmc.YPlane(y0=b)&+openmc.ZPlane(z0=0)&-openmc.ZPlane(z0=c)
    elif k=='Part::Sphere': r=-openmc.Sphere(r=d[0])
    elif k=='Part::Cylinder': r=-openmc.ZCylinder(r=d[0])&+openmc.ZPlane(z0=0)&-openmc.ZPlane(z0=d[1])
    elif k=='Part::Cone':
        a,b,h=d
        if abs(a-b)<1e-12: r=-openmc.ZCylinder(r=a)
        else:
            slope=(b-a)/h; r=-openmc.ZCone(z0=-a/slope,r2=slope*slope)
        r=r&+openmc.ZPlane(z0=0)&-openmc.ZPlane(z0=h)
    elif k in ('Part::Cut','Part::Fuse','Part::Common','Part::MultiFuse'):
        parts=[region(c,openmc) for c in n['children']];r=parts[0]
        for p in parts[1:]:
            if k=='Part::Cut':r=r&~p
            elif k=='Part::Common':r=r&p
            else:r=r|p
    else: raise ValueError('Unsupported CAD: '+k)
    return r.rotate(rotation(n['rotation'])).translate(n['position'])

def dagmc_tally_mapping(items,cfg):
    import copy,re
    from lxml import etree as ET
    rows=cfg.get('cadConversionReport',{}).get('mapping',[])
    if not rows:return items
    mapping={}
    for row in rows:mapping.setdefault(row['sourceCellId'],[]).append(row['dagmcVolumeId'])
    def cells(bins):
        result=[]
        for cid in bins:
            if int(cid) not in mapping:raise ValueError('DAGMC: CAD cell ID has no volume mapping: '+str(cid))
            result.extend(mapping[int(cid)])
        return result
    output=copy.deepcopy(items)
    for item in output:
        if item.get('xml'):
            root=xml_root(item['xml'],'tallies')
            refs=(root.find('tally/filters').text or '').split() if root.find('tally/filters') is not None else []
            for f in root.findall('filter'):
                if f.get('id') not in refs:continue
                kind=f.get('type')
                if kind in ('cell','cellborn','cellfrom'):
                    bins=f.find('bins');bins.text=' '.join(map(str,cells(bins.text.split())))
                elif kind in ('surface','universe','distribcell','cellinstance'):raise ValueError('DAGMC export: reconfigure '+kind+' tally with mesh/material or DAGMC IDs')
            item['xml']=ET.tostring(root,encoding='unicode')
        else:
            for f in item.get('filters',[]):
                if f['type'] in ('cell','cellborn','cellfrom'):f['bins']=cells(f['bins'])
                elif f['type'] in ('surface','universe','distribcell','cellinstance'):raise ValueError('DAGMC export: reconfigure '+f['type']+' tally with mesh/material or DAGMC IDs')
    return output

def dagmc_entity_ids(path):
    """Read MOAB entity-set tags without loading facets or assigning new IDs."""
    import h5py
    with h5py.File(path, 'r') as h5:
        root = h5['tstt']
        start = int(root['sets/list'].attrs['start_id'])
        def tags(name):
            dense = root.get('sets/tags/' + name)
            values = {} if dense is None else {start+i:int(v) for i,v in enumerate(dense)}
            sparse = root.get('tags/' + name)
            if sparse is not None and 'id_list' in sparse:
                values.update((int(k),int(v)) for k,v in zip(sparse['id_list'],sparse['values']))
            return values
        ids=tags('GLOBAL_ID')
        dims=tags('GEOM_DIMENSION')
        return tuple({ids[k] for k,dim in dims.items() if dim==rank and k in ids}
                     for rank in (3,2))


def build(cfg):
    check(cfg)
    import openmc
    xs=os.environ.get('OPENMC_CROSS_SECTIONS') or cfg.get('crossSections','')
    if xs:openmc.config['cross_sections']=xs
    mats=project_materials(cfg['materials'],openmc)
    if cfg.get('cadSnapshotUsed') or (cfg['geometryMode']=='dagmc' and cfg.get('cadConversionReport',{}).get('format')=='dagmc_h5m'):
        for material in mats:material.name='omcps_m'+str(material.id)
    materials=openmc.Materials(mats)
    if xs:materials.cross_sections=xs
    byid={m.id:m for m in mats}
    if cfg['geometryMode']=='xml':
        geometry=openmc.Geometry.from_xml_element(xml_root(cfg['geometryXml'],'geometry'),materials)
    elif cfg['geometryMode']=='dagmc':
        mapping=cfg.get('cadConversionReport',{}).get('mapping',[])
        overrides=cfg.get('dagmcMaterialOverrides',{})
        volume_ids={m['dagmcVolumeId'] for m in mapping if m.get('dagmcVolumeId')}
        if overrides and not volume_ids:
            volume_ids,_=dagmc_entity_ids('geometry.h5m')
        universe=openmc.DAGMCUniverse(filename='geometry.h5m',auto_geom_ids=not bool(mapping or overrides))
        for key,material_id in overrides.items():
            cell_id=int(key)
            if cell_id not in volume_ids or material_id not in byid:
                raise ValueError(f'DAGMC override: unknown volume {key} or material {material_id}')
            universe.add_cell(openmc.DAGMCCell(cell_id=cell_id, fill=byid[material_id]))
            universe.add_material_override(cell_id,[byid[material_id]])
        bounding_id=max(volume_ids|{9999})+1
        world=-openmc.Sphere(surface_id=1000000000,r=cfg['world'],x0=cfg.get('worldCenter',[0,0,0])[0],y0=cfg.get('worldCenter',[0,0,0])[1],z0=cfg.get('worldCenter',[0,0,0])[2],boundary_type='vacuum')
        geometry=openmc.Geometry([openmc.Cell(cell_id=bounding_id,fill=universe,region=world)])
    else:
        world=-openmc.Sphere(x0=cfg.get('worldCenter',[0,0,0])[0],y0=cfg.get('worldCenter',[0,0,0])[1],z0=cfg.get('worldCenter',[0,0,0])[2],r=cfg['world'],boundary_type='vacuum');cells=[];occupied=None
        occupied_ids={b['cellId'] for b in cfg['bodies'] if b.get('cellId')}
        if len(occupied_ids)!=sum(bool(b.get('cellId')) for b in cfg['bodies']):raise ValueError('Duplicate cell IDs')
        for b in cfg['bodies']:
            if b.get('role')=='profile':continue
            r=region(b['csg'],openmc)&world
            cells.append(openmc.Cell(cell_id=b.get('cellId'),name=b['label'],fill=byid.get(b.get('material',0)),region=r))
            occupied=r if occupied is None else occupied|r
        cells.append(openmc.Cell(name='World void',region=world&~occupied))
        geometry=openmc.Geometry(cells)
    from source_support import remap_source_xml
    using_dagmc = cfg['geometryMode']=='dagmc' or bool(cfg.get('cadSnapshotUsed'))
    source_mapping=cfg.get('cadConversionReport',{}).get('mapping',[]) if using_dagmc else None
    settings=openmc.Settings.from_xml_element(xml_root(remap_source_xml(cfg['settingsXml'],source_mapping),'settings')) if cfg.get('settingsXml') else openmc.Settings()
    settings.run_mode=cfg['mode'];settings.batches=cfg['batches'];settings.particles=cfg['particles']
    if cfg['mode']=='eigenvalue':settings.inactive=cfg['inactive']
    settings.photon_transport=(cfg.get('sourceDefinition','basic')=='basic' and cfg['particle']=='photon') or cfg.get('photonTransport',False)
    source=openmc.IndependentSource(space=openmc.stats.Point(cfg['source']),energy=openmc.stats.Discrete([cfg['energy']],[1.0]),particle=cfg['particle'])
    if cfg.get('directional'):source.angle=openmc.stats.Monodirectional(cfg['direction'])
    else:source.angle=openmc.stats.Isotropic()
    source_mode=cfg.get('sourceDefinition','settingsXml' if cfg.get('preserveImportedSource',False) else 'basic')
    if cfg.get('sourceResultTools',{}).get('sourceMode') in ('bank','tokamak','plasmaMesh'):
        settings.source=[]
    elif source_mode=='sources':
        from source_support import build_sources
        settings.source=build_sources(cfg.get('sources',[]),openmc,geometry,materials=mats,dagmc_mapping=source_mapping)
    elif source_mode=='settingsXml':
        if not cfg.get('settingsXml'):raise ValueError('No imported settings document')
    elif source_mode=='basic':settings.source=source
    else:raise ValueError('Unknown source definition '+source_mode)
    def source_particles(source):
        particles=[getattr(source,'particle',None)]
        for child in getattr(source,'sources',[]):particles.extend(source_particles(child))
        return particles
    explicit_particles=[p for s in settings.source for p in source_particles(s)]
    if 'photon' in explicit_particles:settings.photon_transport=True
    if cfg['mode']=='eigenvalue' and any(p not in (None,'neutron') for p in explicit_particles):raise ValueError('Eigenvalue requires neutron sources')
    settings.seed=cfg['seed']
    for key,value in cfg.get('settingsOverrides',{}).items():
        if not hasattr(type(settings),key):raise ValueError('Unsupported OpenMC Settings property '+key)
        setattr(settings,key,value)
    items=cfg.get('tallies')
    if items is None:
        filters=[dict(type='mesh',mesh=dict(type='regular',dimension=cfg['mesh'],lower_left=cfg['lower'],upper_right=cfg['upper'])),dict(type='particle',bins=[cfg['particle']])]
        if cfg.get('energyBins'):filters.append(dict(type='energy',bins=cfg['energyBins']))
        items=[dict(id=1,name='Mesh tally',scores=cfg['scores'],filters=filters)]
    from neutronics import expand_responses,apply_settings
    items=expand_responses(items,openmc)
    model=openmc.Model(geometry=geometry,materials=materials,settings=settings,tallies=build_tallies(dagmc_tally_mapping(items,cfg) if using_dagmc else items,openmc))
    if cfg.get('plotsXml') and cfg.get('toolTask')!='kernel-plot':
        model.plots=openmc.Plots.from_xml_element(xml_root(cfg['plotsXml'],'plots'))
    stable_cells,stable_surfaces=set(),set()
    for universe in geometry.get_all_universes().values():
        if isinstance(universe,openmc.DAGMCUniverse) and not universe.auto_geom_ids:
            volumes,surfaces=dagmc_entity_ids(universe.filename)
            stable_cells.update(volumes)
            stable_surfaces.update(surfaces)
    apply_settings(model,cfg,openmc,stable_cells)
    if cfg.get('solverTasks'):
        from solver_tasks import configure_solver
        configure_solver(model,cfg)
    if model.settings.source and cfg.get('neutronics',{}).get('normalizeSourceWeights',False):
        strength=sum(s.strength for s in model.settings.source)
        if strength<=0:raise ValueError('Sum of source strengths must be positive')
        for source in model.settings.source:source.strength/=strength
    if cfg.get('sourceResultTools'):
        from source_result_tools import configure_source_tools
        configure_source_tools(model,cfg)
    from source_support import validate_source_meshes
    validate_source_meshes(model)
    validate_references(model,openmc,dagmc_ids=stable_cells,dagmc_surface_ids=stable_surfaces)
    if any(t.triggers for t in model.tallies):
        settings.trigger_active=True
        if settings.trigger_max_batches is None:settings.trigger_max_batches=cfg.get('triggerMaxBatches',settings.batches)
    return model

def write_json(path,data):
    target=Path(path);temp=target.with_suffix('.tmp');temp.write_text(json.dumps(data,ensure_ascii=False,indent=2),encoding='utf-8');temp.replace(target)

def settings_changes(model,cfg):
    if not cfg.get('settingsXml'):
        return []
    import openmc
    from lxml import etree
    from collections import defaultdict
    def values(element):
        parts=defaultdict(list)
        for child in element:
            if not isinstance(child.tag,str):
                continue
            if len(child) or child.attrib:
                value=etree.tostring(child,method='c14n').decode('utf-8')
            else:
                value=(child.text or '').strip()
            parts[child.tag].append(value)
        return parts
    native=openmc.Settings.from_xml_element(xml_root(cfg['settingsXml'],'settings'))
    previous=values(native.to_xml_element())
    current=values(model.settings.to_xml_element())
    return [dict(setting=k, imported=previous[k], effective=current[k])
            for k in sorted(previous.keys() | current.keys()) if previous[k]!=current[k]]

def run_library(model,threads,restart=None):
    """Qt controls an isolated libopenmc session; Windows never loads Linux SOs."""
    import openmc.lib as lib
    control=Path('control.json');state=Path('engine-status.json');initialized=False;simulation=False;last_checkpoint=None;stopped=False
    try:
        lib.init(args=['-s',str(threads)]+(['-r',restart] if restart else []));initialized=True
        lib.simulation_init();simulation=True
        while True:
            command={}
            if control.exists():
                try:command=json.loads(control.read_text(encoding='utf-8'))
                except (OSError,json.JSONDecodeError):time.sleep(.05);continue
            action=command.get('action','run')
            if action=='stop':
                if lib.current_batch()>0:lib.statepoint_write('statepoint.interrupted.h5')
                stopped=True;break
            checkpoint=command.get('checkpoint')
            if checkpoint and checkpoint!=last_checkpoint:
                if lib.current_batch()>0:
                    lib.statepoint_write('statepoint.checkpoint.h5');print('OMCP_CHECKPOINT written',flush=True)
                else:print('OMCP_CHECKPOINT requires at least one completed batch',flush=True)
                last_checkpoint=checkpoint
            if action=='pause':
                status('paused',batch=lib.current_batch(),batches=model.settings.batches);time.sleep(.15);continue
            if action=='step':
                command['action']='pause';write_json(control,command)
            batch_state=lib.next_batch()
            status('running',batch=lib.current_batch(),batches=model.settings.batches)
            print(f'OMCP_BATCH {lib.current_batch()} / {model.settings.batches}',flush=True)
            if batch_state:break
        lib.simulation_finalize();simulation=False
        status('stopped' if stopped else 'writing_results',batch=lib.current_batch(),batches=model.settings.batches)
        return 'stopped' if stopped else 'finished'
    finally:
        if simulation:lib.simulation_finalize()
        if initialized:lib.finalize()

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--run',action='store_true');parser.add_argument('--debug',action='store_true');parser.add_argument('--validate',action='store_true');parser.add_argument('--preflight',action='store_true');parser.add_argument('--check-config',action='store_true');parser.add_argument('--restart');parser.add_argument('--threads',type=int,default=1);parser.add_argument('--engine',choices=['subprocess','library'],default='subprocess')
    parser.add_argument('--tool',help='Run a Studio calculation or result tool')
    args=parser.parse_args();os.chdir(Path(__file__).resolve().parent)
    os.environ['OMP_NUM_THREADS']=str(args.threads)
    cfg=json.loads(Path('project.json').read_text(encoding='utf-8'))
    if args.tool:
        cfg['toolTask']=args.tool
        cfg.setdefault('neutronics',{})['workflow']='transport'
    independent=args.tool in ('source-capabilities','source-inspect','source-mesh-info','source-mesh-vtk','source-virtual','source-efficiency-info','source-efficiency','data-library','data-lost','solver-inspect-mg')
    if not independent:
        check(cfg)
    cfg['engine']=args.engine
    if args.debug:
        cfg.setdefault('neutronics',{})['workflow']='transport'
    if args.check_config:print('Configuration syntax checked (not runtime readiness)');return
    status('preparing', phase='校验输入文件摘要')
    begin_manifest(cfg,args);status('building_model')
    if independent:
        if args.tool.startswith('data-'):
            from data_tasks import run_data_task
            run_data_task(args.tool,cfg)
        elif args.tool.startswith('solver-'):
            from solver_tasks import run_solver_task
            run_solver_task(args.tool,None,cfg,args.threads)
        else:
            from source_result_tools import run_source_result_task
            run_source_result_task(args.tool,None,cfg,args.threads)
        status('finished');finish_manifest('finished');return
    import openmc
    # The driver runs in the export directory. Keep staged mesh and source paths relocatable.
    export_only = not (args.run or args.tool or args.preflight or args.validate)
    with openmc.config.patch('resolve_paths', False) if export_only else nullcontext():
        model=build(cfg)
    status('exporting_xml', phase='写入几何、材料、设置和 Tally XML', completed=0, total=2)
    model.export_to_xml()
    status('exporting_xml', phase='写入合并模型 model.xml', completed=1, total=2)
    model.export_to_model_xml()
    status('exporting_xml', phase='XML 已写入', completed=2, total=2)
    print('OpenMC XML generated',flush=True)
    from neutronics import preflight
    needs_transport=args.run or args.preflight or args.validate or (args.tool or '').startswith('solver-') or args.tool in ('source-record','source-tracks')
    status("preflight")
    readiness=preflight(model,cfg,transport=needs_transport)
    readiness['importedSettingsChanges']=settings_changes(model,cfg)
    write_json('preflight-report.json',readiness)
    if readiness['state']=='blocked':
        raise ValueError('Runtime preflight failed: '+ '; '.join(i['message'] for i in readiness['issues'] if i['level']=='error'))
    report=dict(state='exported',geometry=cfg['geometryMode'],cells=[dict(id=c.id,name=c.name,region=str(c.region),material=c.fill.id if isinstance(c.fill,__import__('openmc').Material) else None,fill_type=c.fill_type,fill_id=getattr(c.fill,'id',None)) for c in model.geometry.get_all_cells().values()],materials=[dict(id=m.id,name=m.name) for m in model.materials],tallies=[dict(id=t.id,name=t.name,scores=t.scores,filters=[f.short_name for f in t.filters]) for t in model.tallies],files=['model.xml','geometry.xml','materials.xml','settings.xml','tallies.xml','model.py','tally_support.py','source_support.py','project.json'],openmc=__import__('openmc').__version__)
    report['sourceDefinition']=cfg.get('sourceDefinition','basic')
    report['sourceCount']=len(model.settings.source)
    report['cadConversion']=cfg.get('cadConversionReport')
    write_json('export-report.json',report)
    if args.restart:args.restart=check_restart(args.restart,cfg)
    if args.preflight or args.validate:
        status('checked');finish_manifest('checked');print('Runtime preflight ready; see preflight-report.json',flush=True);return
    if args.tool:
        status('tool',phase=args.tool)
        if args.tool.startswith('kernel-'):
            from geometry_tasks import run_geometry_task
            run_geometry_task(args.tool,model,cfg,args.threads)
        elif args.tool.startswith('solver-'):
            from solver_tasks import run_solver_task
            run_solver_task(args.tool,model,cfg,args.threads)
        elif args.tool.startswith('source-'):
            from source_result_tools import run_source_result_task
            run_source_result_task(args.tool,model,cfg,args.threads)
        else:
            raise ValueError('Unknown Studio task '+args.tool)
        status('finished');finish_manifest('finished');return
    if args.run:
        workflow=cfg.get('neutronics',{}).get('workflow','transport')
        if workflow!='transport':
            if args.restart:raise ValueError('Transport statepoint restart is not an activation restart')
            from neutronics_workflows import run_workflow
            if workflow == 'r2s':
                from solver_tasks import _r2s_window_report
                with _r2s_window_report(cfg, 'cell'):
                    run_workflow(model,cfg,args.threads)
            else:
                run_workflow(model,cfg,args.threads)
            finish_manifest('finished');return
        window_cfg=cfg.get('neutronics',{}).get('variance') or {}
        magic=window_cfg.get('mode')=='magic'
        window=Path('weight_windows.h5')
        before=(window.stat().st_mtime_ns,window.stat().st_size) if magic and window.is_file() else None
        if args.engine=='library':
            status('initializing')
            if args.debug:raise ValueError('Geometry-debug uses subprocess engine; select that engine for overlap debugging')
            outcome=run_library(model,args.threads,args.restart)
        else:
            run_subprocess(model,cfg,args);outcome='finished'
        artifacts={}
        if outcome=='finished' and magic:
            from runtime_support import verify_magic_windows
            status('checking_windows')
            artifacts['weightWindows']=verify_magic_windows(window,before,window_cfg)
            write_json('weight-window-report.json',artifacts['weightWindows'])
            print('权窗已生成 '+str(window.resolve()),flush=True)
        if outcome=='finished':
            status('postprocessing')
        points=list(Path('.').glob('statepoint*.h5'))
        if points:
            from neutronics_results import inspect_statepoint
            last=max(points,key=lambda p:p.stat().st_mtime)
            if outcome=='finished' and cfg.get('sourceResultTools',{}).get('record'):
                from source_result_tools import finalize_source_record
                finalize_source_record(model,dict(cfg,sourceRecordRestart=bool(args.restart)),last)
            inspect_statepoint(last,'results','project.json',progress=lambda done,total: status('postprocessing',phase='整理 tally 结果',completed=done,total=total))
        finish_manifest(outcome,**artifacts)
        if outcome=='finished':
            status('finished',batch=model.settings.batches,batches=model.settings.batches,**artifacts)
    else:status('exported');finish_manifest('exported')
if __name__=='__main__':
    try:main()
    except Exception as exc:
        status('failed',error=str(exc));finish_manifest('failed',error=str(exc));raise
