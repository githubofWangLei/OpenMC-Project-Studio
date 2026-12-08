"""Read DAGMC topology using MOAB's documented H5M entity/set tables.
Coordinates are cm on disk and converted to mm exactly once for native CAD.
"""
import json, pathlib, sys, traceback
import h5py
import numpy as np

def read(path):
 with h5py.File(path, 'r') as f:
  root=f['tstt']; coords=root['nodes/coordinates']; vertices=np.asarray(coords[:],dtype=float)
  if vertices.ndim!=2 or vertices.shape[1]!=3 or not np.isfinite(vertices).all():raise ValueError('Invalid H5M coordinates')
  node_start=int(coords.attrs['start_id']); table=root['sets/list']; sets=np.asarray(table[:]); start=int(table.attrs['start_id'])
  contents=np.asarray(root['sets/contents'][:],dtype=np.int64); children=np.asarray(root['sets/children'][:] if 'children' in root['sets'] else [],dtype=np.int64)
  def members(handle,column=0):
   i=handle-start
   if i<0 or i>=len(sets):raise ValueError('Unknown meshset handle')
   end=int(sets[i,column]);begin=int(sets[i-1,column])+1 if i else 0
   values=(contents if column==0 else children)[begin:end+1].tolist()
   if column==0 and int(sets[i,3])&8:
    if len(values)%2:raise ValueError('Malformed H5M range')
    result=[]
    for a,n in zip(values[::2],values[1::2]):
     if n<0 or n>10000000:raise ValueError('Invalid H5M range size')
     result.extend(range(a,a+n))
    return result
   return values
  def tags(name):
   out={};g=root.get('tags/'+name)
   if g is not None and 'id_list' in g:
    out.update((int(i),v) for i,v in zip(g['id_list'][:],g['values'][:]))
   dense=root.get('sets/tags/'+name)
   if dense is not None:out.update((start+i,v) for i,v in enumerate(dense[:]))
   return out
  dims=tags('GEOM_DIMENSION');ids=tags('GLOBAL_ID');senses=tags('GEOM_SENSE_2');names=tags('NAME')
  triangles={}
  for group in root['elements'].values():
   conn=group['connectivity']
   if conn.ndim!=2 or conn.shape[1]!=3:raise ValueError('Only triangular DAGMC facets are supported')
   first=int(conn.attrs['start_id'])
   for i,t in enumerate(conn[:]):triangles[first+i]=[int(n)-node_start for n in t]
  if not triangles:raise ValueError('H5M has no triangular facets')
  material={}
  for group,name in names.items():
   text=bytes(name).split(b'\0')[0].decode('utf-8',errors='replace')
   if text.startswith('mat:'):
    todo=members(group);visited=set()
    while todo:
     h=todo.pop()
     if h in visited:continue
     visited.add(h)
     if int(dims.get(h,-1))==3:material[h]=text[4:]
     elif start<=h<start+len(sets):todo.extend(members(h))
  volumes=[];skipped=[]
  for handle,dimension in dims.items():
   if int(dimension)!=3:continue
   faces=members(handle,1)
   if not faces:faces=[s for s,pair in senses.items() if handle in pair]
   indices=[]
   for face in faces:
    if int(dims.get(face,-1))!=2:raise ValueError('Volume child is not a surface')
    if face not in senses or handle not in senses[face]:raise ValueError('Missing or inconsistent GEOM_SENSE_2')
    reverse=int(senses[face][1])==handle
    for item in members(face):
     if item in triangles:
      t=triangles[item];indices.append(t[::-1] if reverse else t)
   if not indices:skipped.append(int(ids.get(handle,handle)));continue
   if len(indices)>200000:raise ValueError('Volume exceeds 200000-facet editable CAD limit')
   if min(min(t) for t in indices)<0 or max(max(t) for t in indices)>=len(vertices):raise ValueError('Invalid vertex reference')
   used=sorted({v for t in indices for v in t});mapping={v:i for i,v in enumerate(used)}
   volumes.append(dict(volumeId=int(ids.get(handle,handle)),materialTag=material.get(handle,''),vertices=(vertices[used]*10).tolist(),triangles=[[mapping[v] for v in t] for t in indices]))
  if not volumes:raise ValueError('No explicit DAGMC volumes could be reconstructed')
  return dict(ok=True,volumes=volumes,skippedImplicitVolumes=skipped,sourceUnits='cm',cadUnits='mm',faceted=True)

if __name__=='__main__':
 try:result=read(sys.argv[1])
 except Exception as exc:traceback.print_exc();result=dict(ok=False,error=str(exc))
 pathlib.Path(sys.argv[2]).write_text(json.dumps(result),encoding='utf-8')
