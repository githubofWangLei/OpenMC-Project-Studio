"""Isolated FreeCAD GUI process. CAD data never depends on display tessellation."""
import os, sys, json, base64, tempfile, traceback
import xml.etree.ElementTree as ET
trace = open(os.environ.get('OMCP_TRACE', os.path.join(tempfile.gettempdir(),'omcp-cad.log')), 'w', encoding='utf-8', buffering=1)
sys.stdout = sys.stderr = trace
print('Boot: FreeCAD worker',flush=True)
if os.name == 'nt':
    import ctypes
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
from PySide2 import QtCore, QtWidgets, QtNetwork
print('Qt loaded',flush=True)
if hasattr(QtCore.Qt,'AA_EnableHighDpiScaling'):
    QtWidgets.QApplication.setAttribute(QtCore.Qt.AA_EnableHighDpiScaling,True)
import FreeCAD as App
import FreeCADGui as Gui
import Part
print('CAD modules loaded',flush=True)
app = QtWidgets.QApplication.instance() or QtWidgets.QApplication(sys.argv)
Gui.showMainWindow()
sys.stdout = sys.stderr = trace
print('GUI loaded',flush=True)
window = Gui.getMainWindow()
window.setWindowTitle('OpenMC Studio · FreeCAD')
window.resize(1050, 760)
Gui.activateWorkbench('PartWorkbench')
print('Part workbench loaded',flush=True)
doc = App.newDocument('OpenMCGeometry')
sock = QtNetwork.QTcpSocket()
token = os.environ['OMCP_TOKEN']
busy = False
temp = tempfile.TemporaryDirectory(prefix='omcp_')
converted = {}

def geouned_node(o):
    if any(type(f.Surface).__name__ not in ('Plane','Cylinder','Cone','Sphere','Toroid') for f in o.Shape.Faces):
        raise ValueError(o.Label+': 含非解析曲面，GEOUNED 转换前需简化曲面或使用 DAGMC')
    vendor=os.environ.get('OMCP_CADPYTHON','')
    if not vendor or not os.path.isdir(vendor):raise ValueError('未找到 tools/cadpython GEOUNED 模块')
    if vendor not in sys.path:sys.path.insert(0,vendor)
    import geouned
    folder=os.path.join(temp.name,'geouned_'+o.Name);os.makedirs(folder,exist_ok=True)
    path=os.path.join(folder,'body.step')
    shape=world_shape(o)
    shape.exportStep(path)
    geo=geouned.CadToCsg(settings=geouned.Settings(voidGen=False,outPath=folder))
    geo.load_step_file(filename=path);geo.start()
    # The converter reports suspicious solids when decomposition fails. Do not
    # silently deliver those approximations as completed transport geometry.
    suspicious=os.path.join(folder,'suspicious_solids')
    if os.path.isdir(suspicious) and os.listdir(suspicious):raise ValueError(o.Label+': GEOUNED 报告可疑实体，请检查分解日志')
    stem=os.path.join(folder,'geometry')
    geo.export_csg(geometryName=stem,outFormat=('openmc_xml',),cellSummaryFile=False)
    xml=ET.parse(stem+'.xml').getroot()
    regions=[c.attrib['region'] for c in xml.findall('cell')]
    if not regions:raise ValueError(o.Label+': 未生成有效输运栅元')
    return {'kind':'GEOUNED','surfaces':[dict(s.attrib) for s in xml.findall('surface')],
            'regions':regions,'position':[0,0,0],'rotation':[0,0,0,1]}

def send(data):
    data['token'] = token
    sock.write((json.dumps(data, ensure_ascii=False)+'\n').encode('utf-8'))
    sock.flush()

class Observer:
    def slotChangedObject(self, obj, prop):
        if not busy:
            converted.clear()
            send({'type':'modified'})
    def slotCreatedObject(self, obj): self.slotChangedObject(obj, '')
    def slotDeletedObject(self, obj): self.slotChangedObject(obj, '')
observer = Observer()
App.addDocumentObserver(observer)
class SelectionObserver:
    def notify(self):send({'type':'selection','objects':[o.Name for o in Gui.Selection.getSelection()]})
    def addSelection(self,*args):self.notify()
    def removeSelection(self,*args):self.notify()
    def clearSelection(self,*args):self.notify()
selection_observer=SelectionObserver();Gui.Selection.addObserver(selection_observer)

def node(o, top=False):
    kind = o.TypeId
    p = o.getGlobalPlacement() if top else o.Placement
    result = {'kind':kind, 'position':[v/10 for v in p.Base], 'rotation':list(p.Rotation.Q)}
    props = {'Part::Box':['Length','Width','Height'], 'Part::Sphere':['Radius'],
             'Part::Cylinder':['Radius','Height'], 'Part::Cone':['Radius1','Radius2','Height']}
    if kind in props:
        result['dimensions'] = [float(getattr(o,k))/10 for k in props[kind]]
        for key in ('Angle','Angle1','Angle2','Angle3'):
            if hasattr(o,key):
                value = float(getattr(o,key))
                expected = {'Angle':360,'Angle1':-90,'Angle2':90,'Angle3':360}[key]
                if abs(value-expected)>1e-8: raise ValueError(o.Label+': 部分角度基本体暂不支持 CSG 导出')
    elif kind in ('Part::Cut','Part::Fuse','Part::Common'):
        result['children']=[node(o.Base),node(o.Tool)]
    elif kind == 'Part::MultiFuse': result['children']=[node(x) for x in o.Shapes]
    else: raise ValueError(o.Label+' ('+kind+'): 无解析 CSG 转换器。CAD 文档可保存；输运请使用经验证的 DAGMC H5M。')
    return result

def world_shape(o):
    shape=o.Shape.copy()
    if hasattr(o,'getGlobalPlacement'):
        shape.Placement=o.getGlobalPlacement().multiply(o.Placement.inverse()).multiply(shape.Placement)
    return shape

def visible(o):
    if not o.ViewObject.Visibility:return False
    parent=o.getParentGeoFeatureGroup() if hasattr(o,'getParentGeoFeatureGroup') else None
    return parent is None or visible(parent)

def snapshot(convert=False):
    doc.recompute()
    bodies=[]
    for o in doc.Objects:
        if not hasattr(o,'Shape') or o.Shape.isNull() or not visible(o) or not o.Shape.Solids: continue
        # A PartDesign body's visible tip is represented by its containing body.
        if any(x.TypeId=='PartDesign::Body' for x in o.InList): continue
        b=world_shape(o).BoundBox
        # Any interactive document modification invalidates this cache. Object
        # names remain stable through FCStd reloads; BRep text includes mutable
        # display triangulations and is unsuitable as a persistence checksum.
        fingerprint=o.Name
        row={'id':o.Name,'label':o.Label,'shapeHash':fingerprint,'bounds':[b.XMin/10,b.YMin/10,b.ZMin/10,b.XMax/10,b.YMax/10,b.ZMax/10]}
        row.update(volume_cm3=o.Shape.Volume/1000.,area_cm2=o.Shape.Area/100.,solids=len(o.Shape.Solids))
        if hasattr(o,'OpenMCCellId'):row.update(cellId=o.OpenMCCellId,material=o.OpenMCMaterialId,preview=True,instancePath=o.OpenMCInstancePath)
        try:
            if not o.Shape.isValid(): raise ValueError(o.Label+': CAD 实体无效')
            row['csg']=node(o,True)
        except Exception as exc:
            if fingerprint in converted:row['csg']=converted[fingerprint]
            elif convert:
                try:row['csg']=geouned_node(o);converted[fingerprint]=row['csg']
                except Exception as convert_exc:row['error']=str(convert_exc)
            else:row['error']=str(exc)
        bodies.append(row)
    path=os.path.join(temp.name,'geometry.FCStd')
    doc.recompute(); doc.saveAs(path)
    with open(path,'rb') as f: encoded=base64.b64encode(f.read()).decode('ascii')
    return {'document':encoded,'bodies':bodies}

def execute(req):
    global doc
    command=req['command']
    if command not in ('load','reverse') and App.ActiveDocument:doc=App.ActiveDocument
    if command=='sync': return snapshot()
    if command=='convert': return snapshot(convert=True)
    if command=='point_query':
        output=[]
        for o in doc.Objects:
            if hasattr(o,'OpenMCCellId'):
                shape=world_shape(o)
                output.append({'cellId':o.OpenMCCellId,'inside':[shape.isInside(App.Vector(*[v*10 for v in point]),1e-7,True) for point in req['points']]})
        return {'cells':output}
    if command=='reverse':
        import csg_bridge
        old=doc;doc=App.newDocument('OpenMC_CSG')
        if old:App.closeDocument(old.Name)
        report=csg_bridge.rebuild(req['xml'],doc,float(req.get('radius',100)),int(req.get('maxCells',1000)))
        Gui.activeDocument().activeView().viewAxonometric();Gui.activeDocument().activeView().fitAll()
        result=snapshot();result['reconstruction']=report;return result
    if command=='load':
        converted.clear()
        for body in req.get('bodies',[]):
            if body.get('shapeHash') and body.get('csg',{}).get('kind')=='GEOUNED':converted[body['shapeHash']]=body['csg']
        data=req.get('document','')
        handle,path=tempfile.mkstemp(prefix='restore_',suffix='.FCStd',dir=temp.name);os.close(handle)
        if data:
            with open(path,'wb') as f: f.write(base64.b64decode(data,validate=True))
            candidate=App.openDocument(path)
            old=doc;doc=candidate
            if old and old.Name!=doc.Name: App.closeDocument(old.Name)
        else:
            old=doc;doc=App.newDocument('OpenMCGeometry')
            if old: App.closeDocument(old.Name)
        Gui.activeDocument().activeView().viewAxonometric();Gui.activeDocument().activeView().fitAll()
    elif command=='primitive':
        o=doc.addObject('Part::'+req['shape'],req['shape'])
        values=req['values']
        keys={'Box':['Length','Width','Height'],'Sphere':['Radius'],'Cylinder':['Radius','Height'],'Cone':['Radius1','Radius2','Height']}[req['shape']]
        for key,value in zip(keys,values): setattr(o,key,value)
        o.Placement.Base=App.Vector(*req['position'])
        doc.recompute();Gui.activeDocument().activeView().viewAxonometric();Gui.activeDocument().activeView().fitAll()
    elif command=='import':
        path=req['path']
        if path.lower().endswith('.fcstd'):
            candidate=App.openDocument(path);old=doc;doc=candidate
            if old.Name!=doc.Name: App.closeDocument(old.Name)
        else:
            import ImportGui
            ImportGui.insert(path,doc.Name)
        doc.recompute();Gui.activeDocument().activeView().fitAll()
    elif command=='boolean':
        selected=Gui.Selection.getSelection()
        if len(selected)!=2: raise ValueError('请在 CAD 树中用 Ctrl 选择两个实体；差集为第一个减第二个')
        o=doc.addObject('Part::'+req['operation'],req['operation']);o.Base=selected[0];o.Tool=selected[1]
        selected[0].ViewObject.hide();selected[1].ViewObject.hide();doc.recompute()
    elif command=='fit': Gui.activeDocument().activeView().fitAll()
    elif command=='undo':doc.undo();doc.recompute()
    elif command=='redo':doc.redo();doc.recompute()
    else: raise ValueError('Unknown command')
    return {}

def receive():
    global busy
    while sock.canReadLine():
        req=json.loads(bytes(sock.readLine()).decode('utf-8'))
        if req.get('token')!=token: continue
        busy=True
        try: send({'id':req['id'],'ok':True,'result':execute(req)})
        except Exception as exc:
            traceback.print_exc();send({'id':req['id'],'ok':False,'error':str(exc)})
        finally: busy=False
sock.readyRead.connect(receive)
sock.connected.connect(lambda:send({'type':'ready','window':str(int(window.winId()))}))
sock.disconnected.connect(lambda:os._exit(0))
sock.connectToHost('127.0.0.1',int(os.environ['OMCP_PORT']))
window.show()
app.exec_()
