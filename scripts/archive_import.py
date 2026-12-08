"""Index an OpenMC delivery without executing bundled scripts or unpacking nuclear data."""
import zipfile,pathlib,json,sys,collections,re,shutil,traceback

def inspect(archive,out):
 out=pathlib.Path(out);out.mkdir(parents=True,exist_ok=True)
 with zipfile.ZipFile(archive) as z:
  entries=z.infolist();names={i.filename for i in entries};layouts={}
  for name in names:
   directory, _, leaf = name.rpartition('/')
   parent = directory + '/' if directory else ''
   if leaf == 'model.xml':
    layouts[parent] = 'combined'
   elif leaf == 'geometry.xml' and all(parent+k in names for k in ('materials.xml','settings.xml')):
    layouts.setdefault(parent,'separate')
  if not layouts:raise ValueError('No model.xml or geometry/materials/settings XML files found together in archive')
  candidates=sorted(layouts,key=lambda n:(n.count('/'),-z.getinfo(n+('model.xml' if layouts[n]=='combined' else 'geometry.xml')).file_size,n))
  root=candidates[0]
  import xml.etree.ElementTree as ET
  def parse(data):
   if b'<!DOCTYPE' in data.upper() or b'<!ENTITY' in data.upper():raise ValueError('DTD/entities are forbidden')
   return ET.fromstring(data)
  def node(e):return dict(tag=e.tag,attributes=dict(e.attrib),text=e.text.strip() if e.text else '',children=[node(c) for c in e])
  required=('geometry','materials','settings')
  if layouts[root]=='combined':
   model=parse(z.read(root+'model.xml'))
   if model.tag!='model':raise ValueError('model.xml must contain a model element')
   sections={name:model.find(name) for name in (*required,'tallies')}
  else:
   sections={name:parse(z.read(root+name+'.xml')) for name in (*required,'tallies') if root+name+'.xml' in names}
  for name in required:
   if sections.get(name) is None or sections[name].tag!=name:raise ValueError('Missing OpenMC section: '+name)
  if sections.get('tallies') is None:sections['tallies']=ET.Element('tallies')
  geometry=sections['geometry'];cells=[dict(e.attrib,children=[node(c) for c in e]) for e in geometry.findall('cell')];surfaces=[dict(e.attrib) for e in geometry.findall('surface')]
  ids={int(s['id']) for s in surfaces};materials={int(m.get('id')) for m in sections['materials'].findall('material')};universes={int(c.get('universe',0)) for c in cells};issues=[]
  for c in cells:
   region=c.get('region','');missing=set(map(lambda s:abs(int(s)),re.findall(r'[+-]?\d+',region)))-ids
   if missing:issues.append(dict(cell=c['id'],missingSurfaces=sorted(missing)))
   mat=c.get('material','void')
   if mat!='void':
    absent={int(m) for m in mat.split()}-materials
    if absent:issues.append(dict(cell=c['id'],missingMaterials=sorted(absent)))
   if c.get('fill') and int(c['fill']) not in universes and not any(e.tag in ('lattice','hex_lattice','dagmc_universe') and e.get('id')==c['fill'] for e in geometry):issues.append(dict(cell=c['id'],missingFill=c['fill']))
  for tag,items in [('cell',cells),('surface',surfaces)]:
   counts=collections.Counter(i['id'] for i in items)
   if any(v>1 for v in counts.values()):issues.append(dict(duplicate=tag))
  inventory=[dict(path=i.filename,size=i.file_size,crc32=f'{i.CRC:08x}',compressed=i.compress_size) for i in entries]
  inputs={'geometry.xml','materials.xml','settings.xml','tallies.xml','plots.xml','model.xml'}
  for tree in sections.values():
   for elem in tree.iter():
    refs=[elem.get(key) for key in ('filename','file','library')]
    if elem.tag in ('filename','weight_windows_file'):refs.append(elem.text)
    for value in refs:
     if value:
      rel=pathlib.PurePosixPath(value.strip().replace('\\','/'))
      if not rel.is_absolute() and '..' not in rel.parts:inputs.add(rel.as_posix())
  extracted=[]
  for item in entries:
   if not item.filename.startswith(root) or item.is_dir():continue
   rel=pathlib.PurePosixPath(item.filename[len(root):]);parts=rel.parts
   if not parts or rel.is_absolute() or '..' in parts or any('\\' in part or ':' in part or '\x00' in part for part in parts):raise ValueError('Unsafe archive path')
   # Preserve primary input/scripts/data/source, including source build assets;
   # historical results, nuclear HDF5 and alternative runs remain in the archive.
   if rel.as_posix() not in inputs:
    if len(parts)>1 and parts[0] not in ('data','source'):continue
    if item.file_size>32*1024*1024 or rel.suffix.lower() in ('.h5','.npz','.pyc'):continue
   target=out.joinpath(*parts);target.parent.mkdir(parents=True,exist_ok=True)
   with z.open(item) as source,target.open('wb') as destination:shutil.copyfileobj(source,destination)
   extracted.append(str(rel))
  external=[]
  def dependency(section,tag,path,attribute=None):
   # Keep the original Linux path intact. An archive match is evidence of
   # availability in the delivery, never evidence of ABI/runtime compatibility.
   normalized=path.replace('\\','/')
   suffix='/'.join(normalized.split('/')[-3:])
   matches=[n for n in names if not n.endswith('/') and (n==normalized.lstrip('/') or n==suffix or n.endswith('/'+suffix))]
   row=dict(section=section,tag=tag,path=path,archiveCandidates=sorted(matches),status='in_archive_not_deployed' if matches else 'unresolved')
   if attribute:row['attribute']=attribute
   external.append(row)
  for section,tree in sections.items():
   for element in tree.iter():
    for key in ('library','filename','file'):
     if element.get(key):dependency(section,element.tag,element.get(key),key)
    if element.tag=='cross_sections' and element.text:dependency(section,element.tag,element.text.strip())
  extra={}
  for name in ('r2s_config.json','deployment_report.json','normalization_config.json','data/nuclear_data_requirements.json'):
   if root+name in names:extra[name]=json.loads(z.read(root+name))
  r2s=extra.get('r2s_config.json',{})
  for key in ('chain_file','cross_sections'):
   if isinstance(r2s.get(key),str):dependency('r2s_config.json',key,r2s[key])
  # Cross-check the graph, including filters defined outside individual tallies.
  tally_tree=sections['tallies'];filter_ids={e.get('id') for e in tally_tree.findall('filter')};mesh_ids={e.get('id') for e in tally_tree.findall('mesh')}
  for tally in tally_tree.findall('tally'):
   missing=set((tally.findtext('filters') or '').split())-filter_ids
   if missing:issues.append(dict(tally=tally.get('id'),missingFilters=sorted(missing)))
  for filt in tally_tree.findall('filter'):
   if filt.get('type') in ('mesh','meshborn','meshsurface') and (filt.findtext('bins') or '').strip() not in mesh_ids:issues.append(dict(filter=filt.get('id'),missingMesh=filt.findtext('bins')))
  for tag,tree in [('material',sections['materials']),('filter',tally_tree),('mesh',tally_tree),('tally',tally_tree)]:
   duplicates=[key for key,count in collections.Counter(e.get('id') for e in tree.findall(tag)).items() if count>1]
   if duplicates:issues.append(dict(duplicate=tag,ids=duplicates))
  report=dict(ok=True,archive=str(pathlib.Path(archive).resolve()),projectRoot=str(out.resolve()),selectedRoot=root,candidateRoots=candidates,entryCount=len(entries),uncompressedBytes=sum(i.file_size for i in entries),inventory=inventory,extractedFiles=extracted,geometryIndex=dict(cells=cells,surfaces=surfaces,universes=sorted(universes),surfaceTypes=dict(collections.Counter(s['type'] for s in surfaces))),sections={k:node(v) for k,v in sections.items() if k!='geometry'},issues=issues,externalDependencies=external,auxiliary=extra,scope='Complete primary XML syntax/structure and references indexed; archive binaries/results catalogued, not executed; CAD reconstruction and transport readiness are separate checks')
  report['readiness']=dict(inputReferences='passed' if not issues else 'failed',cadReconstruction='not_validated',compiledSource='not_deployed',customRuntime='not_validated',nuclearData='catalogued_not_deployed',r2s='configuration_only',transport='not_run')
  (out/'project-import-report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8');return report

if __name__=='__main__':
 try:r=inspect(sys.argv[1],sys.argv[2])
 except Exception as e:traceback.print_exc();r=dict(ok=False,error=str(e))
 pathlib.Path(sys.argv[3]).write_text(json.dumps(r,ensure_ascii=False),encoding='utf-8')
