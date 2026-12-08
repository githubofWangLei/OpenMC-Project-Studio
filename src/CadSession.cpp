#include "StudioLanguage.h"
#include "NativeRuntime.h"
#include "CadSession.h"
#include "StudioAppearance.h"
#include "CadImport.h"
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <Standard_Failure.hxx>
#include <cmath>
#include <BRepAdaptor_Surface.hxx>
#include <gp_Pln.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
CadSession::CadSession(QWidget* parent):QWidget(parent){
 setObjectName("nativeCadWorkspace");auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
 auto tools=new QHBoxLayout;auto title=new QLabel(uiText("OpenCASCADE · 原生几何工作区"));title->setStyleSheet("font-weight:600;color:#35536c;padding:5px");tools->addWidget(title);tools->addStretch();
 view=new NativeViewport;
 auto filter=new QToolButton;filter->setObjectName("smartSelectionButton");filter->setText(uiText("智能选择"));filter->setIcon(StudioAppearance::icon("auto"));filter->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);filter->setPopupMode(QToolButton::InstantPopup);
 filter->setToolTip(uiText("默认智能识别点、边、面和体，无需切换类型。框选优先选体或面，没有面时选边，再选点。高级限定仅用于特殊情况。"));
 auto menu=new QMenu(filter);auto advanced=new QMenu(uiText("高级：限定选择类型"),menu);auto group=new QActionGroup(filter);group->setObjectName("selectionFilterActions");group->setExclusive(true);
 for(auto entry:QList<QPair<QString,QString>>{{uiText("智能选择"),"auto"},{uiText("仅选体"),"body"},{uiText("仅选面"),"face"},{uiText("仅选边"),"edge"},{uiText("仅选顶点"),"vertex"}}){
  auto action=(entry.second=="auto"?menu:advanced)->addAction(StudioAppearance::icon(entry.second),entry.first);action->setData(entry.second);action->setObjectName("selectionFilter_"+entry.second);action->setCheckable(true);action->setChecked(entry.second=="auto");group->addAction(action);
  connect(action,&QAction::triggered,this,[this,filter,entry]{view->setSelectionMode(entry.second);filter->setText(entry.first);filter->setIcon(StudioAppearance::icon(entry.second));});
 }
 menu->addSeparator();menu->addMenu(advanced);filter->setMenu(menu);tools->addWidget(filter);
 connect(view,&NativeViewport::fullScreenRequested,this,&CadSession::fullScreenRequested);
 layout->addLayout(tools);layout->addWidget(view,1);
 connect(view,&NativeViewport::selectionChanged,this,&CadSession::selectionChanged);connect(view,&NativeViewport::contextRequested,this,&CadSession::contextRequested);connect(view,&NativeViewport::message,this,&CadSession::output);connect(view,&NativeViewport::deleteRequested,this,&CadSession::deleteRequested);
 previewTimer.setSingleShot(true);previewTimer.setInterval(80);connect(&previewTimer,&QTimer::timeout,this,[this]{updateEditPreview(editValue);});connect(view,&NativeViewport::editValueChanged,this,[this](double value){editValue=value;previewTimer.start();});connect(view,&NativeViewport::editAccepted,this,[this]{finishDirectEdit(true);});connect(view,&NativeViewport::editCancelled,this,[this]{finishDirectEdit(false);});
}
bool CadSession::start(const QString& value){if(!value.isEmpty())python=value;QTimer::singleShot(0,this,[this]{emit connected();});return true;}
void CadSession::remember(){undoStack.append(GeometryState{bodies,cadAssembly});if(undoStack.size()>25)undoStack.removeFirst();redoStack.clear();}
QJsonObject CadSession::deleteObjects(const QStringList& bodyIds,const QStringList& nodeIds){
 QSet<QString> removingBodies(bodyIds.begin(),bodyIds.end()),removingNodes(nodeIds.begin(),nodeIds.end());
 if(removingBodies.isEmpty()&&removingNodes.isEmpty())throw std::runtime_error(uiText("请选择要删除的实体或装配"));
 if(removingBodies.contains("world"))throw std::runtime_error(uiText("世界边界框只能隐藏"));

 // STEP occurrence IDs include the import and full instance path. Source nodes
 // are stored parent first, including assembly nodes with no displayable body.
 QSet<QString> missingNodes=removingNodes;
 for(const auto& value:cadAssembly){
  const auto node=value.toObject();const auto id=node["id"].toString();
  missingNodes.remove(id);
  if(removingNodes.contains(node["parent"].toString()))removingNodes.insert(id);
 }
 QSet<QString> changedNodes,missingBodies=removingBodies;
 QHash<QString,QJsonArray> survivingBodyIds;
 QVector<CadBody> remaining;
 remaining.reserve(bodies.size());
 for(const auto& body:bodies){
  const auto id=body.data["id"].toString(),node=body.data["assemblyNode"].toString();
  missingBodies.remove(id);
  if(removingBodies.contains(id)||removingNodes.contains(node))changedNodes.insert(node);
  else{
   remaining.append(body);
   if(!node.isEmpty())survivingBodyIds[node].append(id);
  }
 }
 if(!missingNodes.isEmpty()||!missingBodies.isEmpty())throw std::runtime_error(uiText("所选实体或装配已失效，请重新选择"));

 // Prune an emptied branch while keeping original empty nodes elsewhere.
 QSet<QString> hasSurvivingChild;
 for(qsizetype i=cadAssembly.size();i>0;--i){
  const auto node=cadAssembly.at(i-1).toObject();
  const auto id=node["id"].toString(),parent=node["parent"].toString();
  if(changedNodes.contains(id)&&!survivingBodyIds.contains(id)&&!hasSurvivingChild.contains(id))removingNodes.insert(id);
  if(removingNodes.contains(id))changedNodes.insert(parent);
  else hasSurvivingChild.insert(parent);
 }
 QJsonArray assembly;
 for(const auto& value:cadAssembly){
  auto node=value.toObject();const auto id=node["id"].toString();
  if(removingNodes.contains(id))continue;
  if(changedNodes.contains(id)&&node.contains("bodyIds"))node["bodyIds"]=survivingBodyIds.value(id);
  assembly.append(node);
 }
 remember();bodies=std::move(remaining);cadAssembly=std::move(assembly);
 view->selectIds({});updateScene();emit modified();return snapshot();
}
bool CadSession::updateCsgMaterials(const QStringList& ids,int material,const QString& geometryHash){
 QSet<QString> selected(ids.begin(),ids.end()),found;
 auto groups=csgDisplay["groups"].toArray();auto overrides=csgDisplay["cellMaterialOverrides"].toObject();
 for(int i=0;i<groups.size();++i){
  auto group=groups[i].toObject();auto id="CSG_"+QString::number(group["cellId"].toInt());
  if(!selected.contains(id))continue;
  found.insert(id);overrides[id]=material;group["material"]=material;groups[i]=group;
 }
 // Previously unsampled void cells may acquire a visible boundary.
 if(found!=selected)return false;
 if(!csgDisplay.contains("meshGeometrySha256"))csgDisplay["meshGeometrySha256"]=csgDisplay["geometrySha256"];
 csgDisplay["geometrySha256"]=geometryHash;csgDisplay["cellMaterialOverrides"]=overrides;csgDisplay["groups"]=groups;
 view->setCsgMaterial(selected,material);return true;
}
void CadSession::setCsgDisplay(QJsonObject display){view->setCsgDisplay(display,false);csgDisplay=display;updateScene(true);}
QJsonArray CadSession::worldBounds()const{
 auto box=csgDisplay["bounds_mm"].toArray();if(box.size()==6)for(int axis=0;axis<3;++axis){double margin=qMax(10.,(box[axis+3].toDouble()-box[axis].toDouble())*.03);if(box[axis].toDouble()<displayWorld[axis].toDouble())displayWorld[axis]=box[axis].toDouble()-margin;if(box[axis+3].toDouble()>displayWorld[axis+3].toDouble())displayWorld[axis+3]=box[axis+3].toDouble()+margin;}
 for(const auto& body:bodies){auto bounds=CadModel::bounds(body);if(bounds.size()!=6)continue;for(int axis=0;axis<3;++axis){double margin=qMax(10.,(bounds[axis+3].toDouble()-bounds[axis].toDouble())*.05);if(bounds[axis].toDouble()<displayWorld[axis].toDouble())displayWorld[axis]=bounds[axis].toDouble()-margin;if(bounds[axis+3].toDouble()>displayWorld[axis+3].toDouble())displayWorld[axis+3]=bounds[axis+3].toDouble()+margin;}}
 return displayWorld;
}
void CadSession::updateScene(bool fit){CadModel::assignDisplayColors(bodies);view->setScene(bodies,worldBounds(),worldVisible);if(fit)view->fit();}
QJsonObject CadSession::snapshot()const{QJsonArray rows;for(const auto& b:bodies)rows.append(CadModel::describe(b));auto world=worldBounds();QJsonArray center;double r2=0;for(int i=0;i<3;++i){center.append((world[i].toDouble()+world[i+3].toDouble())/20.);r2+=std::pow((world[i+3].toDouble()-world[i].toDouble())/2,2);}QJsonObject result{{"document",""},{"bodies",rows},{"nativeKernel","OpenCASCADE 7.9.3"},{"worldBounds_mm",world},{"displayWorldBounds_mm",world},{"displayWorldVisible",worldVisible},{"worldCenter",center},{"worldRadius_cm",std::sqrt(r2)/10.}};result["cadAssembly"]=cadAssembly;if(!csgDisplay.isEmpty())result["csgDisplay"]=csgDisplay;if(!legacyDocument.isEmpty())result["legacyDocument"]=QString::fromLatin1(legacyDocument.toBase64());if(!reconstruction.isEmpty())result["reconstruction"]=reconstruction;return result;}
void CadSession::setMaterial(const QStringList& ids,int material){for(auto& b:bodies)if(ids.contains(b.data["id"].toString())){b.data["material"]=material;b.data.remove("materialUnresolved");}updateScene();emit materialsChanged(ids,material);}
void CadSession::setVisible(const QStringList& ids,bool visible){
 auto hidden=csgDisplay.value("hiddenCells").toArray();for(auto id:ids)if(id.startsWith("CSG_")){if(visible){for(int i=hidden.size()-1;i>=0;--i)if(hidden[i].toString()==id)hidden.removeAt(i);}else if(!hidden.contains(id))hidden.append(id);}if(!csgDisplay.isEmpty())csgDisplay["hiddenCells"]=hidden;view->setCsgVisible(ids,visible);if(ids.contains("world"))worldVisible=visible;for(auto& b:bodies)if(ids.contains(b.data["id"].toString()))b.data["visible"]=visible;auto selected=view->selectedIds();if(!visible)for(auto id:ids)selected.removeAll(id);view->selectIds(selected);updateScene();emit displayChanged();emit selectionChanged(selected);}
QJsonObject CadSession::bridge(QString operation,QJsonObject request){
 QString executable=python;if(executable.endsWith("pythonw.exe",Qt::CaseInsensitive))executable.replace(executable.size()-11,11,"python.exe");if(!QFileInfo::exists(executable))throw std::runtime_error(uiText("此兼容导入/CSG导出需要可选FreeCAD Python；原生STEP、选择与建模不需要它。"));QTemporaryDir dir;if(operation=="convert"&&!QFile::copy(":/scripts/cad_export.py",dir.filePath("cad_export.py")))throw std::runtime_error(uiText("无法准备 GEOUNED 转换器"));QFile resource(":/scripts/native_bridge.py");resource.open(QIODevice::ReadOnly);QFile script(dir.filePath("native_bridge.py"));script.open(QIODevice::WriteOnly);script.write(resource.readAll());script.close();QFile adapterResource(":/scripts/simplecad_adapter.py");adapterResource.open(QIODevice::ReadOnly);QFile adapter(dir.filePath("simplecad_adapter.py"));adapter.open(QIODevice::WriteOnly);adapter.write(adapterResource.readAll());adapter.close();request["simplecadPath"]=studioResourcePath("third_party/SimpleCAD");request["operation"]=operation;request["vendor"]=studioResourcePath("tools/cadpython");QFile input(dir.filePath("request.json"));input.open(QIODevice::WriteOnly);input.write(QJsonDocument(request).toJson());input.close();auto env=cadConverterEnvironment(executable,"freecad");env.remove("QT_QPA_PLATFORM");QProcess process;process.setProcessEnvironment(env);process.setWorkingDirectory(dir.path());QProgressDialog progress(operation=="simplecad"?uiText("SimpleCAD正在计算…"):uiText("GEOUNED / 兼容转换正在计算…"),uiText("取消"),0,0,this);progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);QEventLoop loop;QTimer timeout;timeout.setSingleShot(true);bool cancelled=false,timedOut=false;connect(&process,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),&loop,&QEventLoop::quit);connect(&process,&QProcess::errorOccurred,&loop,&QEventLoop::quit);connect(&process,&QProcess::readyReadStandardOutput,this,[&]{emit output(QString::fromUtf8(process.readAllStandardOutput()));});connect(&progress,&QProgressDialog::canceled,&loop,[&]{cancelled=true;process.kill();});connect(&timeout,&QTimer::timeout,&loop,[&]{timedOut=true;process.kill();});process.start(executable,{script.fileName(),input.fileName(),dir.filePath("result.json")});timeout.start(10*60*1000);if(process.state()!=QProcess::NotRunning)loop.exec();timeout.stop();QObject::disconnect(&progress,nullptr,&loop,nullptr);progress.close();if(cancelled||timedOut)throw std::runtime_error(cancelled?uiText("操作已取消，几何未改变"):uiText("转换进程超时"));QFile f(dir.filePath("result.json"));if(!f.open(QIODevice::ReadOnly))throw std::runtime_error((uiText("兼容转换失败：")+QString::fromUtf8(process.readAllStandardError())).toStdString());auto o=QJsonDocument::fromJson(f.readAll()).object();if(!o["ok"].toBool())throw std::runtime_error(o["error"].toString().toStdString());return o;
}
QVector<CadBody> CadSession::decodeProjectBodies(const QJsonArray& rows,const std::function<void(QString,int,int)>& progress){
 QVector<CadBody> result;
 result.reserve(rows.size());
 int serial=1;
 if(progress&&!rows.isEmpty())progress(uiText("恢复 CAD 实体和几何属性"),0,rows.size());
 for(const auto& value:rows){
  const auto row=value.toObject();
  CadBody body;
  body.data=row;
  body.data.remove("brep");
  body.shape=row.contains("brep")?CadModel::fromBrep(row["brep"].toString()):CadModel::fromCsg(row["csg"].toObject());
  if(body.data["cellId"].toInt()<=0)body.data["cellId"]=serial;
  serial=qMax(serial,body.data["cellId"].toInt()+1);
  if(row.contains("brep")){
   // OCCT can round coordinates when serializing a decoded shape. Keep the
   // original representation until an edit invalidates the shape cache.
   CadModel::describe(body,false);
   body.serializedBrep=row["brep"].toString();
  }else if(progress)CadModel::describe(body);
  result.append(std::move(body));
  if(progress)progress(uiText("恢复 CAD 实体和几何属性"),result.size(),rows.size());
 }
 return result;
}
QJsonObject CadSession::loadDocument(const QJsonObject& r,const QVector<CadBody>* prepared){
 if(importBusy)throw std::runtime_error(uiText("正在导入几何，请等待完成或取消"));
 if(isEditing())finishDirectEdit(false);
 auto document=QByteArray::fromBase64(r["document"].toString().toLatin1());
 if(document.isEmpty())document=QByteArray::fromBase64(r["legacyDocument"].toString().toLatin1());
 auto report=r["reconstruction"].toObject();
 QVector<CadBody> loaded;
 if(prepared)loaded=*prepared;
 else{
  auto rows=r["bodies"].toArray();
  const bool legacy=std::any_of(rows.begin(),rows.end(),[](const QJsonValue& v){
   auto row=v.toObject();return !row.contains("brep")&&!row.contains("csg");
  });
  if(legacy&&!r["geometryXml"].toString().isEmpty())
   loaded=CadModel::fromXml(r["geometryXml"].toString(),r["world"].toDouble(100),r["maxPreviewCells"].toInt(1000),report);
  else{
   if(legacy){
    if(document.isEmpty())throw std::runtime_error(uiText("旧工程没有可恢复的BRep、CSG或文档"));
    rows=bridge("legacy",{{"document",QString::fromLatin1(document.toBase64())},{"bodies",rows}})["bodies"].toArray();
   }
   loaded=decodeProjectBodies(rows);
  }
 }
 auto display=r["csgDisplay"].toObject();
 view->setCsgDisplay(display,false);
 csgDisplay=display;
 bodies=std::move(loaded);
 legacyDocument=std::move(document);
 reconstruction=report;
 cadAssembly=r["cadAssembly"].toArray();
 worldVisible=r["displayWorldVisible"].toBool(true);
 displayWorld={-500,-500,-500,500,500,500};
 auto saved=r["displayWorldBounds_mm"].toArray();
 if(saved.size()==6){
  bool valid=true;
  for(int i=0;i<3;++i)valid&=std::isfinite(saved[i].toDouble())&&std::isfinite(saved[i+3].toDouble())&&saved[i].toDouble()<saved[i+3].toDouble();
  if(valid)displayWorld=saved;
 }
 nextId=1;
 for(const auto& body:bodies)nextId=qMax(nextId,body.data["cellId"].toInt()+1);
 undoStack.clear();redoStack.clear();
 view->selectIds({});
 updateScene(true);
 return snapshot();
}
QJsonObject CadSession::call(QJsonObject request){try{return execute(request);}catch(const Standard_Failure& e){throw std::runtime_error(e.GetMessageString());}}
QJsonObject CadSession::execute(QJsonObject r){QString command=r["command"].toString();if(importBusy)throw std::runtime_error(uiText("正在导入几何，请等待完成或取消"));if(isEditing()&&!QStringList{"sync","view","view_state","fit","annotations"}.contains(command))finishDirectEdit(false);
 if(!csgDisplay.isEmpty()&&!(command=="import"&&r["replace"].toBool())&&!QStringList{"sync","view","view_state","fit","annotations","load","reverse"}.contains(command))throw std::runtime_error(uiText("当前是只读CSG曲面显示；不能把显示网格作为CAD实体编辑。请编辑原始XML或导入STEP模型。"));
 if(command=="sync")return snapshot();
 if(command=="delete_objects")return deleteObjects(r["ids"].toVariant().toStringList(),r["nodes"].toVariant().toStringList());
 if(command=="annotations"){if(r.contains("grid"))view->setGridVisible(r["grid"].toBool());if(r.contains("origin"))view->setOriginVisible(r["origin"].toBool());return view->cameraState();}
 if(command=="delete_selection"){
  if(view->selectedIds().contains("world"))throw std::runtime_error(uiText("世界边界框可隐藏，不能作为材料实体删除；请使用隐藏选中项。"));
  auto ids=view->selectedIds();auto shapes=view->selectedShapes();bool face=false;for(auto selected:shapes)face|=selected.ShapeType()==TopAbs_FACE;
  if(face){if(ids.size()!=1)throw std::runtime_error(uiText("删除面修复一次只支持一个几何体"));int index=-1;for(int i=0;i<bodies.size();++i)if(ids.contains(bodies[i].data["id"].toString()))index=i;if(index<0)throw std::runtime_error(uiText("没有有效选择"));auto result=CadModel::removeFaces(bodies[index].shape,shapes);remember();bodies[index].shape=result;bodies[index].data.remove("csg");bodies[index].data.remove("preview");view->selectIds({});updateScene();emit modified();return snapshot();}
  if(ids.isEmpty())throw std::runtime_error(uiText("请先选择几何体或倒角面"));
  for(auto selected:shapes)if(selected.ShapeType()==TopAbs_EDGE||selected.ShapeType()==TopAbs_VERTEX)throw std::runtime_error(uiText("边 / 顶点不能直接删除；请选倒角面修复，或三击选体后删除"));
  return deleteObjects(ids,{});
 }

 if(command=="append_import"){
  QVector<CadBody> candidate;QSet<int> used;for(auto b:bodies)used.insert(b.data["cellId"].toInt());int serial=nextId;
  for(auto v:r["bodies"].toArray()){auto row=v.toObject();CadBody body;body.shape=CadModel::fromBrep(row["brep"].toString());if(!BRepCheck_Analyzer(body.shape).IsValid())throw std::runtime_error(uiText("导入BRep无效"));row.remove("brep");int id=row["cellId"].toInt();if(id<=0||used.contains(id)){while(used.contains(serial))++serial;id=serial++;}used.insert(id);row["cellId"]=id;row["id"]="Imported_"+QUuid::createUuid().toString(QUuid::Id128);body.data=row;candidate.append(body);}
  if(candidate.isEmpty())throw std::runtime_error(uiText("没有可导入实体"));remember();bodies+=candidate;nextId=serial;for(auto body:bodies)nextId=qMax(nextId,body.data["cellId"].toInt()+1);updateScene(true);emit modified();return snapshot();
 }

 if(command=="load")return loadDocument(r);
 if(command=="import"){
  QScopedValueRollback<bool> busy(importBusy,true);QString path=r["path"].toString();QVector<CadBody> imported;QJsonObject report;QJsonArray importedAssembly;int serial=r["replace"].toBool()?1:nextId;
  QString suffix=QFileInfo(path).suffix().toLower();if(suffix=="step"||suffix=="stp"||suffix=="brep"){auto result=CadImport::read(path,serial,this);imported=result.bodies;report=result.report;importedAssembly=result.assembly;}
  else if(suffix=="fcstd"){for(auto v:bridge("legacy",{{"path",path}})["bodies"].toArray()){auto o=v.toObject();CadBody b;b.shape=CadModel::fromBrep(o["brep"].toString());b.data=o;b.data.remove("brep");b.data["cellId"]=serial++;if(CadModel::bounds(b.shape).size()==6)imported<<b;}}
  else throw std::runtime_error(uiText("原生导入支持STEP/STP、BRep；FCStd为兼容转换。"));
  if(imported.isEmpty())throw std::runtime_error(uiText("没有可显示的几何，原工程未更改"));
  // Commit only after the isolated worker has returned a complete result.
  auto oldBodies=bodies;auto oldAssembly=cadAssembly;auto oldCsg=csgDisplay;auto oldWorld=displayWorld;auto oldSelected=view->selectedIds();int oldId=nextId;
  QProgressDialog displayProgress(uiText("正在创建几何视图…"),uiText("取消"),0,100,this);displayProgress.setObjectName("cadDisplayProgress");displayProgress.setWindowTitle(uiText("导入几何"));displayProgress.setWindowModality(Qt::ApplicationModal);displayProgress.setMinimumDuration(0);displayProgress.setAutoReset(false);displayProgress.setAutoClose(false);QElapsedTimer tick;tick.start();bool viewEnabled=view->isEnabled();view->setEnabled(false);
  auto restoreProgress=qScopeGuard([&]{view->setPreparationProgress({});view->setEnabled(viewEnabled);});
  view->setPreparationProgress([&](QString stage,int done,int total){if(tick.elapsed()<50&&done<total)return;tick.restart();displayProgress.setLabelText(stage+QString(" %1 / %2").arg(done).arg(total));displayProgress.setValue((stage==uiText("创建几何显示")?0:50)+done*50/qMax(1,total));QCoreApplication::processEvents();if(displayProgress.wasCanceled())throw std::runtime_error(uiText("导入显示已取消，原工程未更改"));});
  try{if(r["replace"].toBool()){bodies.clear();cadAssembly={};csgDisplay={};view->setCsgDisplay({});}for(auto node:importedAssembly)cadAssembly.append(node);bodies+=imported;nextId=serial;for(const auto& b:bodies)nextId=qMax(nextId,b.data["cellId"].toInt()+1);view->selectIds({});updateScene(true);}
  catch(...){view->setPreparationProgress({});displayProgress.close();bodies=oldBodies;cadAssembly=oldAssembly;csgDisplay=oldCsg;displayWorld=oldWorld;nextId=oldId;view->setCsgDisplay(oldCsg);updateScene();view->selectIds(oldSelected);throw;}
  view->setPreparationProgress({});displayProgress.close();
  if(r["replace"].toBool()){undoStack.clear();redoStack.clear();legacyDocument.clear();reconstruction={};}else{undoStack.append(GeometryState{oldBodies,oldAssembly});if(undoStack.size()>25)undoStack.removeFirst();redoStack.clear();}
  emit output(QString(uiText("CAD导入完成：%1 个对象；空几何 %2 个；拓扑警告 %3 个；显示网格警告 %4 个\n导入日志：%5")).arg(imported.size()).arg(report["emptyParts"].toArray().size()).arg(report["invalidParts"].toArray().size()).arg(report["meshWarnings"].toArray().size()).arg(report["logFile"].toString()));
  importBusy=false;emit modified();auto result=snapshot();result["importReport"]=report;return result;
 }
 if(command=="primitive"){
  QString type=r["shape"].toString();auto dims=r["values"].toArray(),pos=r["position"].toArray();CadBody b;b.shape=CadModel::primitive(type,dims,pos);QJsonArray d,p;for(auto v:dims)d.append(v.toDouble()/10);for(auto v:pos)p.append(v.toDouble()/10);int id=nextId++;b.data={{"id","Body_"+QUuid::createUuid().toString(QUuid::Id128)},{"cellId",id},{"label",type+" "+QString::number(id)},{"material",0},{"visible",true},{"cadColor","#7da9c7"},{"csg",QJsonObject{{"kind","Part::"+type},{"dimensions",d},{"position",p},{"rotation",QJsonArray{0,0,0,1}}}},{"placement",QJsonObject{{"position_mm",pos},{"rotation",QJsonArray{1,0,0,0,1,0,0,0,1}}}},{"assemblyPath",QJsonArray{uiText("原生建模")}},{"assemblyKeys",QJsonArray{"native"}}};remember();bodies<<b;updateScene(true);view->selectIds({b.data["id"].toString()});emit modified();return snapshot();
 }
 if(command=="reverse"){setCsgDisplay({});QJsonObject report;auto loaded=CadModel::fromXml(r["xml"].toString(),r["radius"].toDouble(100),r["maxCells"].toInt(1000),report);remember();bodies=loaded;reconstruction=report;nextId=1;for(auto b:bodies)nextId=qMax(nextId,b.data["cellId"].toInt()+1);updateScene(true);return snapshot();}
 if(command=="boolean"){
  auto selected=view->selectedIds();if(selected.size()!=2)throw std::runtime_error(uiText("请选中两个体，差集为第一个减第二个"));int a=-1,b=-1;for(int i=0;i<bodies.size();++i){if(bodies[i].data["id"]==selected[0])a=i;if(bodies[i].data["id"]==selected[1])b=i;}if(a<0||b<0)throw std::runtime_error(uiText("选择失效"));auto x=bodies[a],y=bodies[b];QString kind=r["operation"].toString();CadBody result;result.shape=kind=="Cut"?BRepAlgoAPI_Cut(x.shape,y.shape).Shape():kind=="Common"?BRepAlgoAPI_Common(x.shape,y.shape).Shape():BRepAlgoAPI_Fuse(x.shape,y.shape).Shape();if(result.shape.IsNull()||CadModel::bounds(result.shape).isEmpty()||!BRepCheck_Analyzer(result.shape).IsValid())throw std::runtime_error(uiText("布尔结果无效"));int id=nextId++;result.data={{"id","Body_"+QUuid::createUuid().toString(QUuid::Id128)},{"cellId",id},{"label",kind+" "+QString::number(id)},{"material",x.data["material"]==y.data["material"]?x.data["material"]:QJsonValue(0)},{"visible",true},{"cadColor",x.data["cadColor"]},{"assemblyPath",QJsonArray{uiText("原生建模")}},{"assemblyKeys",QJsonArray{"native"}}};if(x.data.contains("csg")&&y.data.contains("csg"))result.data["csg"]=QJsonObject{{"kind","Part::"+kind},{"children",QJsonArray{x.data["csg"],y.data["csg"]}},{"position",QJsonArray{0,0,0}},{"rotation",QJsonArray{0,0,0,1}}};remember();bodies.removeAt(qMax(a,b));bodies.removeAt(qMin(a,b));bodies<<result;updateScene();view->selectIds({result.data["id"].toString()});emit modified();return snapshot();
 }
 if(command=="fillet"||command=="chamfer"){
  auto ids=view->selectedIds();auto shapes=view->selectedShapes();if(ids.size()!=1||shapes.isEmpty())throw std::runtime_error(uiText("请使用边选择模式选择同一体的边"));int index=-1;for(int i=0;i<bodies.size();++i)if(ids.contains(bodies[i].data["id"].toString()))index=i;if(index<0)throw std::runtime_error(uiText("没有有效体"));double value=r["value"].toDouble();if(value<=0)throw std::runtime_error(uiText("半径/距离必须为正"));TopoDS_Shape result;if(command=="fillet"){BRepFilletAPI_MakeFillet f(bodies[index].shape);for(auto s:shapes){if(s.ShapeType()!=TopAbs_EDGE)throw std::runtime_error(uiText("需要选择边"));f.Add(value,TopoDS::Edge(s));}f.Build();if(!f.IsDone())throw std::runtime_error(uiText("倒圆角失败"));result=f.Shape();}else {BRepFilletAPI_MakeChamfer f(bodies[index].shape);for(auto s:shapes){if(s.ShapeType()!=TopAbs_EDGE)throw std::runtime_error(uiText("需要选择边"));f.Add(value,TopoDS::Edge(s));}f.Build();if(!f.IsDone())throw std::runtime_error(uiText("倒角失败"));result=f.Shape();}if(!BRepCheck_Analyzer(result).IsValid())throw std::runtime_error(uiText("结果无效"));remember();bodies[index].shape=result;bodies[index].data.remove("csg");bodies[index].data.remove("preview");updateScene();emit modified();return snapshot();
 }
 if(command=="translate"){
  auto ids=view->selectedIds();if(ids.isEmpty())throw std::runtime_error(uiText("请先选中体"));auto p=r["position"].toArray();if(p.size()!=3)throw std::runtime_error(uiText("平移需要三个数值"));gp_Trsf t;t.SetTranslation(gp_Vec(p[0].toDouble(),p[1].toDouble(),p[2].toDouble()));remember();for(auto& b:bodies)if(ids.contains(b.data["id"].toString())){auto placement=b.data["placement"].isObject()?b.data["placement"].toObject():CadModel::placement(b.shape);b.shape=BRepBuilderAPI_Transform(b.shape,t,true).Shape();auto old=placement["position_mm"].toArray();if(old.size()!=3)old=QJsonArray{0,0,0};placement["position_mm"]=QJsonArray{old[0].toDouble()+p[0].toDouble(),old[1].toDouble()+p[1].toDouble(),old[2].toDouble()+p[2].toDouble()};b.data["placement"]=placement;if(b.data.contains("csg")){auto c=b.data["csg"].toObject();auto pos=c["position"].toArray();c["position"]=QJsonArray{pos[0].toDouble()+p[0].toDouble()/10,pos[1].toDouble()+p[1].toDouble()/10,pos[2].toDouble()+p[2].toDouble()/10};b.data["csg"]=c;}}updateScene();emit modified();return snapshot();
 }
 if(command=="cache_conversion"){for(auto v:r["bodies"].toArray()){auto row=v.toObject();for(auto& b:bodies)if(b.data["id"]==row["id"]&&row.contains("csg")){b.data["csg"]=row["csg"];b.data.remove("error");}}return snapshot();}
 if(command=="simplecad"){
  auto tool=r["tool"].toString();auto ids=view->selectedIds();QJsonArray rows;auto detail=view->selectionInfo()["elements"].toArray();for(auto b:bodies)if(ids.contains(b.data["id"].toString())){auto row=CadModel::describe(b);for(auto v:detail){auto e=v.toObject();if(e["id"]==row["id"])row["selectedFaces"]=e["faces"];}rows.append(row);}
  if(rows.isEmpty()&&tool!="rectangle"&&tool!="circle"&&tool!="polygon")throw std::runtime_error(uiText("请先选择几何体或轮廓"));
  if(tool=="delete")return deleteObjects(ids,{});
  if(tool=="copy"){remember();auto originals=bodies;for(auto b:originals)if(ids.contains(b.data["id"].toString())){b.data["id"]="Body_"+QUuid::createUuid().toString(QUuid::Id128);b.data["cellId"]=nextId++;b.data["label"]=b.data["label"].toString()+" copy";b.data.remove("displayColor");b.data.remove("assemblyNode");bodies.append(b);}view->selectIds({});updateScene();emit modified();return snapshot();}
  auto result=bridge("simplecad",{{"bodies",rows},{"tool",tool},{"arguments",r["arguments"]}});auto candidate=bodies;int candidateId=nextId;QStringList selected;for(auto v:result["bodies"].toArray()){auto row=v.toObject();CadBody b;b.shape=CadModel::fromBrep(row["brep"].toString());if(!BRepCheck_Analyzer(b.shape).IsValid())throw std::runtime_error(uiText("SimpleCAD结果未通过有效性检查"));row.remove("brep");row.remove("selectedFaces");row.remove("csg");row.remove("preview");row.remove("error");bool append=row.take("append").toBool();if(append){row.remove("displayColor");row.remove("assemblyNode");row["id"]="Body_"+QUuid::createUuid().toString(QUuid::Id128);row["cellId"]=candidateId++;row["visible"]=true;row["assemblyPath"]=QJsonArray{"SimpleCAD"};row["assemblyKeys"]=QJsonArray{"simplecad"};}row["simplecadOperation"]=tool;b.data=row;bool replaced=false;if(!append)for(auto& original:candidate)if(original.data["id"]==row["id"]){original=b;replaced=true;break;}if(append)candidate.append(b);else if(!replaced)throw std::runtime_error(uiText("SimpleCAD选择已失效，结果未应用"));selected<<row["id"].toString();}remember();bodies=candidate;nextId=candidateId;updateScene(true);view->selectIds(selected);emit modified();return snapshot();
 }
 if(command=="convert"){QJsonArray rows;for(const auto& b:bodies)rows.append(CadModel::describe(b));if(!rows.isEmpty())for(auto v:bridge("convert",{{"bodies",rows}})["bodies"].toArray()){auto o=v.toObject();for(auto& b:bodies)if(b.data["id"]==o["id"]){if(o.contains("csg")){b.data["csg"]=o["csg"];b.data.remove("error");b.data["converterWarnings"]=o["converterWarnings"];}else{b.data.remove("csg");b.data.remove("converterWarnings");b.data["error"]=o["error"];}}}return snapshot();}
 if(command=="undo"||command=="redo"){
  auto& from=command=="undo"?undoStack:redoStack;auto& to=command=="undo"?redoStack:undoStack;
  if(!from.isEmpty()){
   to.append(GeometryState{bodies,cadAssembly});auto restored=from.takeLast();
   bodies=std::move(restored.bodies);cadAssembly=std::move(restored.assembly);
   auto ids=view->selectedIds();QSet<QString> available{"world"};
   for(const auto& body:bodies)available.insert(body.data["id"].toString());
   ids.removeIf([&](const QString& id){return !available.contains(id);});view->selectIds(ids);
   updateScene();emit modified();
  }
  return snapshot();
 }
 if(command=="view"){view->setView(r["orientation"].toString(),r["selectedOnly"].toBool());return view->cameraState();}
 if(command=="view_state")return view->cameraState();
 if(command=="fit"){view->fit();return {};}
 if(command=="select"){QStringList ids;for(auto v:r["ids"].toArray())ids<<v.toString();view->selectIds(ids);return {};}
 if(command=="point_query"){QJsonArray cells;for(auto b:bodies){QJsonArray flags;for(auto v:r["points"].toArray()){auto p=v.toArray();BRepClass3d_SolidClassifier c(b.shape,gp_Pnt(p[0].toDouble()*10,p[1].toDouble()*10,p[2].toDouble()*10),1e-7);flags.append(c.State()==TopAbs_IN||c.State()==TopAbs_ON);}cells.append(QJsonObject{{"cellId",b.data["cellId"]},{"inside",flags}});}return {{"cells",cells}};}
 throw std::runtime_error(uiText("未知原生CAD命令"));
}

void CadSession::beginDirectEdit(QString tool){
 if(isEditing())finishDirectEdit(false);auto ids=view->selectedIds();if(ids.contains("world"))throw std::runtime_error(uiText("世界框为边界几何，请选择材料实体进行建模；世界框可以单独隐藏。"));auto topology=view->selectedShapes();if(ids.size()!=1||topology.isEmpty())throw std::runtime_error(uiText("请选中同一几何体上的面或边"));int index=-1;for(int i=0;i<bodies.size();++i)if(ids.contains(bodies[i].data["id"].toString()))index=i;if(index<0)throw std::runtime_error(uiText("选择失效"));gp_Vec normal;gp_Pnt anchor;GProp_GProps props;
 if(tool=="push_pull"){if(topology.size()!=1||topology[0].ShapeType()!=TopAbs_FACE)throw std::runtime_error(uiText("推拉需要一个平面"));auto face=TopoDS::Face(topology[0]);BRepAdaptor_Surface surface(face);if(surface.GetType()!=GeomAbs_Plane)throw std::runtime_error(uiText("当前鼠标推拉支持平面"));normal=gp_Vec(surface.Plane().Axis().Direction());if(face.Orientation()==TopAbs_REVERSED)normal.Reverse();BRepGProp::SurfaceProperties(face,props);anchor=props.CentreOfMass();}
 else {for(auto shape:topology)if(shape.ShapeType()!=TopAbs_EDGE)throw std::runtime_error(uiText("圆角 / 倒角请先选边"));BRepGProp::LinearProperties(topology[0],props);anchor=props.CentreOfMass();}
 editBody=index;editTool=tool;editBase=bodies[index].shape;editTopology=topology;editValue=tool=="push_pull"?0:1;editValid=false;view->startEdit(tool,editValue,normal,anchor);updateEditPreview(editValue);
}
void CadSession::updateEditPreview(double value){
 if(!isEditing())return;editValue=value;editValid=false;try{editCandidate=CadModel::directEdit(editBase,editTopology,editTool,value);editValid=true;view->showPreview(editCandidate);view->setEditFeedback(QString(uiText("%1预览 · %2 mm")).arg(editTool=="push_pull"?uiText("推拉"):editTool=="chamfer"?uiText("倒角"):uiText("圆角")).arg(value,0,'f',3),true);}catch(const Standard_Failure& e){editCandidate.Nullify();view->showPreview(TopoDS_Shape());view->setEditFeedback(QString::fromUtf8(e.GetMessageString()),false);}catch(const std::exception& e){editCandidate.Nullify();view->showPreview(TopoDS_Shape());view->setEditFeedback(QString::fromUtf8(e.what()),false);}
}
void CadSession::finishDirectEdit(bool commit){
 if(!isEditing())return;previewTimer.stop();if(commit){updateEditPreview(view->currentEditValue());if(!editValid){emit output(uiText("直接编辑预览无效，未应用；请修改数值或取消。"));return;}}auto result=editCandidate;int index=editBody;QString tool=editTool;double value=editValue;view->stopEdit();editTool.clear();editBody=-1;editCandidate.Nullify();editBase.Nullify();editTopology.clear();if(!commit||(tool=="push_pull"&&std::abs(value)<1e-8))return;remember();bodies[index].shape=result;bodies[index].data.remove("csg");bodies[index].data.remove("preview");bodies[index].data["lastDirectEdit"]=QJsonObject{{"tool",tool},{"value_mm",value}};updateScene();emit modified();emit directEditCommitted();
}
