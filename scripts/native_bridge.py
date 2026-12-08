"""Optional headless FCStd migration/GEOUNED exporter; never imports FreeCADGui."""
import base64,json,os,pathlib,sys,tempfile,traceback,zlib,struct,logging
import FreeCAD as App
import Part
sys.path.insert(0,str(pathlib.Path(__file__).parent))
request=json.loads(pathlib.Path(sys.argv[1]).read_text(encoding='utf-8'))
def encode(shape):
 raw=shape.exportBrepToString().encode();return base64.b64encode(struct.pack('>I',len(raw))+zlib.compress(raw)).decode()
def decode(encoded):
 raw=base64.b64decode(encoded);s=Part.Shape();s.importBrepFromString(zlib.decompress(raw[4:]).decode());return s
try:
 with tempfile.TemporaryDirectory(prefix='omcps_native_') as folder:
  rows=[]
  if request['operation']=='simplecad':
   from simplecad_adapter import operate
   rows=operate(request,decode,encode)['bodies']
  elif request['operation']=='legacy':
   path=request.get('path')
   if not path:
    path=os.path.join(folder,'legacy.FCStd');pathlib.Path(path).write_bytes(base64.b64decode(request['document']))
   doc=App.openDocument(path);original={b['id']:b for b in request.get('bodies',[])}
   for o in doc.Objects:
    if not hasattr(o,'Shape') or o.Shape.isNull() or not o.Shape.Solids:continue
    if original and o.Name not in original:continue
    if not original and any(x.TypeId=='PartDesign::Body' for x in o.InList):continue
    shape=o.Shape.copy();shape.Placement=o.getGlobalPlacement().multiply(o.Placement.inverse()).multiply(shape.Placement)
    row=original.get(o.Name,dict(id=o.Name,label=o.Label,material=0,visible=True));row['brep']=encode(shape);rows.append(row)
  else:
   from cad_export import convert
   for index,row in enumerate(request['bodies']):
    if row.get('role')=='profile':continue
    row.pop('csg',None)
    try:
     if row.get('preview'):raise ValueError('有界显示预览缺少完整输运几何')
     shape=decode(row['brep'])
     sub=pathlib.Path(folder)/str(index);sub.mkdir()
     step=sub/'body.step';shape.exportStep(str(step))
     body={k:v for k,v in row.items() if k not in ('brep','csg','displayBrep')};body['step']=str(step)
     payload=dict(format='openmc_xml',vendor=request['vendor'],output=str(sub),materials=[],bodies=[body])
     converted=convert(payload)
     if converted['state']!='exported':raise ValueError(converted['error'])
     row['csg']=converted['bodies'][0]['csg'];row['converterWarnings']=converted['warnings']
    except Exception as exc:row['error']=str(exc)
    rows.append(row)
  logging.shutdown()  # GEOUNED's Windows file handlers must close before cleanup.
  result=dict(ok=True,bodies=rows)
except Exception as exc:
 traceback.print_exc();result=dict(ok=False,error=str(exc))
pathlib.Path(sys.argv[2]).write_text(json.dumps(result,ensure_ascii=False),encoding='utf-8')
