"""Source configuration adapters. XML is parsed by the installed OpenMC API."""
import copy
from pathlib import Path
from tally_support import xml_root

def distribution(value, openmc):
    if value is None:
        return None
    value = dict(value)
    kind = value.pop('type')
    constructors = {
        'point':'Point', 'box':'Box', 'cartesian':'CartesianIndependent',
        'cylindrical':'CylindricalIndependent', 'spherical':'SphericalIndependent',
        'isotropic':'Isotropic', 'monodirectional':'Monodirectional',
        'polar_azimuthal':'PolarAzimuthal', 'discrete':'Discrete', 'uniform':'Uniform',
        'watt':'Watt', 'maxwell':'Maxwell', 'normal':'Normal', 'tabular':'Tabular',
        'powerlaw':'PowerLaw', 'legendre':'Legendre', 'mixture':'Mixture',
    }
    if kind not in constructors:
        raise ValueError('Unsupported source distribution '+kind+'; use native source XML for other types')
    for key, item in list(value.items()):
        if isinstance(item, dict) and 'type' in item:
            value[key] = distribution(item, openmc)
        elif key == 'distribution':
            value[key] = [distribution(v, openmc) for v in item]
    constructor=getattr(openmc.stats, constructors[kind])
    # Some OpenMC builds expose a second basis direction. Select a safe
    # perpendicular reference when the polar axis is parallel to its default.
    if kind=='polar_azimuthal' and 'reference_vwu' not in value:
        import inspect
        if 'reference_vwu' in inspect.signature(constructor).parameters:
            axis=value.get('reference_uvw',[0,0,1])
            value['reference_vwu']=[0.,1.,0.] if abs(axis[0])>0.9*sum(x*x for x in axis)**.5 else [1.,0.,0.]
    for key in ('reference_uvw','reference_vwu'):
        if key in value:value[key]=[float(v) for v in value[key]]
    return constructor(**value)

def remap_domain_ids(ids,domain,mapping):
    if not mapping or domain=='material':return list(ids)
    if domain!='cell':raise ValueError('Reconfigure source Universe constraints for the DAGMC model')
    bycell={}
    for row in mapping:bycell.setdefault(row['sourceCellId'],[]).append(row['dagmcVolumeId'])
    result=[]
    for cid in ids:
        if int(cid) not in bycell:raise ValueError('Source constraint CAD cell has no DAGMC mapping: '+str(cid))
        result.extend(bycell[int(cid)])
    return result

def remap_source_xml(text,mapping):
    if not mapping:return text
    from lxml import etree as ET
    raw=text.encode('utf-8')
    if b'<!DOCTYPE' in raw.upper() or b'<!ENTITY' in raw.upper():raise ValueError('DTD/entity is not accepted')
    root=ET.fromstring(raw,parser=ET.XMLParser(resolve_entities=False,no_network=True))
    for source in root.iter('source'):
        constraints=source.find('constraints')
        if constraints is None:constraints=source
        ids=constraints.find('domain_ids');domain=constraints.findtext('domain_type')
        if ids is not None and domain:
            ids.text=' '.join(map(str,remap_domain_ids(ids.text.split(),domain,mapping)))
    return ET.tostring(root,encoding='unicode')

def source_xml_root(text):
    from lxml import etree as ET
    raw = text.encode('utf-8')
    if b'<!DOCTYPE' in raw.upper() or b'<!ENTITY' in raw.upper():
        raise ValueError('DTD/entity is not accepted')
    root = ET.fromstring(raw, parser=ET.XMLParser(resolve_entities=False, no_network=True, remove_blank_text=True))
    if root.tag == 'model':
        root = root.find('settings')
    if root is None or root.tag not in ('source', 'sources', 'settings'):
        raise ValueError('Expected source, sources, settings or model XML')
    return root


def build_sources(items, openmc, geometry, materials=None, dagmc_mapping=None):
    sources=[]; mesh_elements={}; roots=[]
    # All source XML contexts share one mesh namespace. Refuse conflicting IDs.
    import lxml.etree as ET
    for item in items:
        if not item.get('xml'):
            roots.append(None); continue
        root = source_xml_root(remap_source_xml(item['xml'],dagmc_mapping))
        roots.append(root)
        for mesh in root.findall('mesh'):
            mid=int(mesh.get('id')); signature=ET.tostring(mesh,method='c14n')
            if mid in mesh_elements and mesh_elements[mid][0]!=signature:
                raise ValueError('Conflicting source mesh ID '+str(mid))
            mesh_elements[mid]=(signature,mesh)
    meshes={mid:openmc.MeshBase.from_xml_element(e) for mid,(_,e) in mesh_elements.items()}
    for item,root in zip(items,roots):
        if root is not None:
            elements=[root] if root.tag=='source' else root.findall('source')
            if not elements:raise ValueError('Source XML has no source element')
            sources.extend(openmc.SourceBase.from_xml_element(e,meshes) for e in elements)
            continue
        kind=item.get('type','independent'); strength=float(item.get('strength',1.0))
        constraints=copy.deepcopy(item.get('constraints',{}))
        if 'domain_ids' in constraints:
            domain=constraints.pop('domain_type','cell')
            domain_ids=remap_domain_ids(constraints.pop('domain_ids'),domain,dagmc_mapping)
            if dagmc_mapping and domain=='cell':
                constraints['domains']=[openmc.Cell(cell_id=i) for i in domain_ids]
            else:
                objects={m.id:m for m in materials} if domain=='material' and materials is not None else {'cell':geometry.get_all_cells,'material':geometry.get_all_materials,'universe':geometry.get_all_universes}[domain]()
                constraints['domains']=[objects[i] for i in domain_ids]
        if kind=='file':
            path=item['filename']
            if not Path(path).is_file():raise ValueError('Source bank not found: '+path)
            source=openmc.FileSource(path,strength=strength,constraints=constraints)
        elif kind=='compiled':
            source=openmc.CompiledSource(item['library'],item.get('parameters'),strength=strength,constraints=constraints)
        elif kind=='independent':
            source=openmc.IndependentSource(
                space=distribution(item.get('space'),openmc),
                angle=distribution(item.get('angle',{'type':'isotropic'}),openmc),
                energy=distribution(item.get('energy'),openmc),
                time=distribution(item.get('time'),openmc),
                particle=item.get('particle','neutron'),strength=strength,constraints=constraints)
        else:raise ValueError('Unsupported source type '+kind)
        sources.append(source)
    if not sources:raise ValueError('Current project source list is empty')
    if sum(s.strength for s in sources)<=0:raise ValueError('Source strengths must have a positive sum')
    return sources

def validate_source_meshes(model):
    """Imported source/tally contexts must not give one mesh ID two meanings."""
    from lxml import etree as ET
    definitions={}
    def register(mesh):
        if mesh is None:return
        signature=ET.tostring(mesh.to_xml_element(),method='c14n')
        if mesh.id in definitions and definitions[mesh.id]!=signature:
            raise ValueError('Source/tally mesh definitions conflict for mesh ID '+str(mesh.id))
        definitions[mesh.id]=signature
    def source_meshes(source):
        register(getattr(source,'mesh',None))
        register(getattr(getattr(source,'space',None),'mesh',None))
        for child in getattr(source,'sources',[]):source_meshes(child)
    for source in model.settings.source:source_meshes(source)
    for tally in model.tallies:
        for filter in tally.filters:register(getattr(filter,'mesh',None))
