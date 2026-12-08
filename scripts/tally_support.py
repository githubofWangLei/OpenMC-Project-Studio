"""Version-aware OpenMC tally construction and lossless imported XML contexts."""
import copy
from pathlib import Path
from lxml import etree as ET

def xml_root(text,tag):
    raw=text.encode('utf-8')
    if b'<!DOCTYPE' in raw.upper() or b'<!ENTITY' in raw.upper():raise ValueError('DTD/entity is not accepted')
    root=ET.fromstring(raw,parser=ET.XMLParser(resolve_entities=False,no_network=True))
    if root.tag=='model':root=root.find(tag)
    if root is None or root.tag!=tag:raise ValueError('Expected <'+tag+'>')
    return root

def material_from_config(m,openmc):
    if m.get('ncrystal'):
        return openmc.Material.from_ncrystal(m['ncrystal'], material_id=m['id'], name=m['name'])
    if m.get('xml'):
        mat=openmc.Material.from_xml_element(xml_root(m['xml'],'material'))
        if mat.id!=m['id']:raise ValueError('Material summary ID differs from XML; edit XML ID as well')
        return mat
    mat=openmc.Material(material_id=m['id'],name=m['name'])
    mat.set_density(m.get('densityUnits','g/cm3'),m['density'])
    if m.get('temperature') is not None:mat.temperature=m['temperature']
    for n in m['nuclides']:
        method=mat.add_element if n['type']=='element' else mat.add_nuclide
        method(n['name'],n['fraction'],percent_type=m.get('fractionType','ao'))
    for sab in m.get('sab',[]):mat.add_s_alpha_beta(sab)
    return mat

def project_materials(definitions, openmc):
    by_id = {item['id']: item for item in definitions}
    built, active = {}, set()
    def resolve(ident):
        if ident not in by_id:
            raise ValueError(f'Mixture refers to missing material {ident}')
        if ident in active:
            raise ValueError(f'Material {ident}: circular mixture reference')
        if ident not in built:
            row = by_id[ident]
            recipe = row.get('mixture')
            if recipe:
                active.add(ident)
                parts = recipe['components']
                fractions = [p['fraction'] for p in parts]
                import math
                if not fractions or not all(math.isfinite(v) and v > 0 for v in fractions) or not math.isclose(sum(fractions), 1., rel_tol=1e-8):
                    raise ValueError(f'Mixture {ident}: component fractions must be positive and sum to one')
                parents = [resolve(p['material']) for p in parts]
                built[ident] = openmc.Material.mix_materials(parents, fractions, recipe['basis'], material_id=ident, name=row['name'])
                active.remove(ident)
            else:
                built[ident] = material_from_config(row,openmc)
        return built[ident]
    return [resolve(row['id']) for row in definitions]

def make_mesh(data,openmc):
    types={'regular':'RegularMesh','rectilinear':'RectilinearMesh','cylindrical':'CylindricalMesh','spherical':'SphericalMesh','unstructured':'UnstructuredMesh'}
    kind=data.get('type','regular')
    if kind not in types:raise ValueError('Unsupported mesh '+kind)
    if kind=='unstructured':
        mesh=openmc.UnstructuredMesh(data['filename'],data.get('library','moab'))
    elif kind=='cylindrical':mesh=openmc.CylindricalMesh(data['r_grid'],data['z_grid'])
    elif kind=='spherical':mesh=openmc.SphericalMesh(data['r_grid'])
    else:mesh=getattr(openmc,types[kind])()
    for key,value in data.items():
        if key in ('type','filename','library','id'):continue
        if not hasattr(type(mesh),key):raise ValueError('Unsupported mesh property '+key)
        setattr(mesh,key,value)
    return mesh

def make_filter(data,openmc):
    kind=data['type'].lower();classes={n.lower().removesuffix('filter'):getattr(openmc,n) for n in dir(openmc) if n.endswith('Filter')}
    if kind not in classes:raise ValueError(f'{kind} is unavailable in OpenMC {openmc.__version__}; preserve/import its XML using a compatible runtime')
    cls=openmc.CellBornFilter if kind=='cellborn' else classes[kind]
    if kind.startswith('mesh'):
        mesh=make_mesh(data['mesh'],openmc)
        result=cls(mesh,data['bins']) if kind=='meshmaterial' else cls(mesh)
    elif kind=='energyfunction':result=cls(data['energy'],data['y'],interpolation=data.get('interpolation','linear-linear'))
    elif kind in ('legendre','sphericalharmonics'):result=cls(data['order'])
    elif kind=='spatiallegendre':result=cls(data['order'],data['axis'],data['minimum'],data['maximum'])
    elif kind in ('zernike','zernikeradial'):result=cls(data['order'],x=data.get('x',0),y=data.get('y',0),r=data.get('r',1))
    elif kind=='distribcell':result=cls(data.get('cell',data.get('bins',[1])[0]))
    else:result=cls(data['bins'])
    for prop in ('translation','rotation','cosine'):
        if prop in data:setattr(result,prop,data[prop])
    return result

def canonical(e):
    element=copy.deepcopy(e)
    for child in element.iter():
        if child.text is not None:child.text=' '.join(child.text.split())
        child.tail=None
    return ET.tostring(element,method='c14n')

def build_tallies(items,openmc):
    root=ET.Element('tallies');seen={};ids=set();configs=[]
    for item in items:
        ident=item['id']
        if ident<=0 or ident in ids:raise ValueError('Duplicate/invalid tally ID '+str(ident))
        ids.add(ident)
        if not item.get('xml'):configs.append(item);continue
        context=xml_root(item['xml'],'tallies');chosen=context.findall('tally')
        if len(chosen)!=1 or int(chosen[0].get('id',chosen[0].findtext('id','0')))!=ident:raise ValueError('Imported tally XML must contain exactly its declared tally ID')
        for node in context:
            key=(node.tag,node.get('id',''))
            if key in seen:
                if canonical(node)!=seen[key]:raise ValueError('Conflicting imported tally definitions: '+str(key))
            else:seen[key]=canonical(node);root.append(copy.deepcopy(node))
    result=openmc.Tallies.from_xml_element(root)
    # Imported IDs are allocated first; generated filters/meshes then obtain
    # independent IDs and cannot accidentally capture imported references.
    for item in configs:
        tally=openmc.Tally(tally_id=item['id'],name=item.get('name',''))
        tally.scores=item['scores'];tally.nuclides=item.get('nuclides',['total'])
        tally.filters=[make_filter(f,openmc) for f in item.get('filters',[])]
        if item.get('estimator'):tally.estimator=item['estimator']
        if 'multiply_density' in item:tally.multiply_density=item['multiply_density']
        for data in item.get('triggers',[]):
            trigger=openmc.Trigger(data['type'],data['threshold']);trigger.scores=data.get('scores',['all']);trigger.ignore_zeros=data.get('ignore_zeros',False);tally.triggers.append(trigger)
        if item.get('derivative'):
            d=item['derivative'];tally.derivative=openmc.TallyDerivative(variable=d['variable'],material=d.get('material'),nuclide=d.get('nuclide'))
        result.append(tally)
    return result

def validate_references(model,openmc,dagmc_ids=None,dagmc_surface_ids=None):
    if isinstance(model.geometry.root_universe,openmc.DAGMCUniverse):return
    cells=set(model.geometry.get_all_cells())|set(dagmc_ids or []);materials={m.id for m in model.materials}
    ids={openmc.CellFilter:cells,openmc.CellBornFilter:cells,openmc.CellFromFilter:cells,openmc.DistribcellFilter:cells,openmc.MaterialFilter:materials,openmc.MaterialFromFilter:materials,openmc.UniverseFilter:set(model.geometry.get_all_universes()),openmc.SurfaceFilter:set(model.geometry.get_all_surfaces())|set(dagmc_surface_ids or ())}
    for tally in model.tallies:
        for f in tally.filters:
            if isinstance(f,openmc.CellInstanceFilter) and any(int(row[0]) not in cells for row in f.bins):raise ValueError(f'Tally {tally.id}: missing cell-instance cell ID')
            if isinstance(f,openmc.MeshMaterialFilter) and any(int(row[1]) not in materials for row in f.bins):raise ValueError(f'Tally {tally.id}: missing mesh-material material ID')
            for cls,available in ids.items():
                if isinstance(f,cls):
                    missing=set(map(int,f.bins))-available
                    if missing:raise ValueError(f'Tally {tally.id}: {cls.__name__} references absent IDs {sorted(missing)}')
        kinds={f.short_name.lower() for f in tally.filters}
        if 'current' in tally.scores and not set(tally.scores)<={'current','flux'}:raise ValueError('current can only be combined with flux')
        if 'pulse-height' in tally.scores and (not kinds<={'cell','energy'} or 'cell' not in kinds):raise ValueError('pulse-height requires cell and optional energy filters only')
        if 'energyout' in kinds and tally.estimator not in (None,'analog'):raise ValueError('Outgoing-energy tally requires analog estimator')
        if tally.derivative is not None and tally.derivative.material is not None and tally.derivative.material not in materials:raise ValueError(f'Tally {tally.id}: derivative material is absent')

def collect_assets(cfg):
    """External mesh resources that must travel with the exported project."""
    paths=[]
    for item in cfg.get('tallies',[]):
        if item.get('xml'):
            for mesh in xml_root(item['xml'],'tallies').findall('mesh'):
                p=mesh.get('filename') or mesh.findtext('filename')
                if p:paths.append(p)
        for f in item.get('filters',[]):
            mesh=f.get('mesh',{})
            if mesh.get('filename'):paths.append(mesh['filename'])
    return paths
