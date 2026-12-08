#include "StudioLanguage.h"
#include "SourceConfig.h"
#include "SourceResultTools.h"
#include "RunFiles.h"
#include "CadRunExport.h"
#include "MainWindow.h"
#include "Paths.h"
#include "XmlImport.h"
#include "ConfigEditors.h"
#include "StudioAppearance.h"
#include <QtXml>
#include <Standard_Failure.hxx>
#include <cmath>
#ifdef Q_OS_UNIX
#include <signal.h>
#endif
namespace {
QJsonArray vectorText(QString text,int count){
 auto parts=text.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts);
 if(parts.size()!=count)throw std::runtime_error(QString(uiText("需要 %1 个数值")).arg(count).toStdString());
 QJsonArray result;for(auto p:parts){bool ok;double d=p.toDouble(&ok);if(!ok||!std::isfinite(d))throw std::runtime_error(uiText("请输入有限数值"));result.append(d);}return result;
}
QString vectorString(QJsonArray a){QStringList s;for(auto n:a)s<<QString::number(n.toDouble(),'g',14);return s.join(", ");}
QString shellQuote(QString s){s.replace("'","'\"'\"'");return "'"+s+"'";}
void writeFile(QString path,QByteArray bytes){QSaveFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())throw std::runtime_error((uiText("无法写入 ")+path).toStdString());}
QJsonObject readJson(QString path){QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("无法打开文件"));QJsonParseError e;auto d=QJsonDocument::fromJson(f.readAll(),&e);if(e.error!=QJsonParseError::NoError||!d.isObject())throw std::runtime_error(uiText("JSON格式无效"));return d.object();}
// DrvFS must be able to atomically replace this file while Windows polls it.
QJsonObject readLiveStatus(const QString& path){
#ifdef Q_OS_WIN
 auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),
     GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(handle==INVALID_HANDLE_VALUE)return {};
 LARGE_INTEGER length{};QByteArray bytes;DWORD count=0;
 if(GetFileSizeEx(handle,&length)&&length.QuadPart>0&&length.QuadPart<=1048576){
  bytes.resize(length.QuadPart);
  if(!ReadFile(handle,bytes.data(),DWORD(bytes.size()),&count,nullptr)||count!=DWORD(bytes.size()))bytes.clear();
 }
 CloseHandle(handle);
 return QJsonDocument::fromJson(bytes).object();
#else
 try{return readJson(path);}catch(...){return {};}
#endif
}

QJsonArray legacyTally(const QJsonObject& o){
 QJsonArray filters{QJsonObject{{"type","mesh"},{"mesh",QJsonObject{{"type","regular"},{"dimension",o["mesh"]},{"lower_left",o["lower"]},{"upper_right",o["upper"]}}}},QJsonObject{{"type","particle"},{"bins",QJsonArray{o["particle"]}}}};
 if(!o["energyBins"].toArray().isEmpty())filters.append(QJsonObject{{"type","energy"},{"bins",o["energyBins"]}});
 return {QJsonObject{{"id",1},{"name","Mesh tally"},{"scores",o["scores"]},{"filters",filters}}};
}
}
MainWindow::MainWindow(){
 Q_INIT_RESOURCE(viewer);
 auto area=QGuiApplication::primaryScreen()->availableGeometry();resize(qMin(1650,area.width()-40),qMin(1020,area.height()-60));move(area.center()-QPoint(width()/2,height()/2));buildUi();
 connect(&job,&QProcess::started,this,[this]{if(preparingRun&&stopRequested)stop();});
 connect(&job,&QProcess::readyReadStandardOutput,this,[this]{auto bytes=job.readAllStandardOutput();if(!preparingRun)appendProcessOutput(pendingStdout,bytes);});
 connect(&job,&QProcess::readyReadStandardError,this,[this]{appendProcessOutput(pendingStderr,job.readAllStandardError());});
 connect(&job,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
  appendLog(uiText("任务错误：")+job.errorString());
  if(e==QProcess::FailedToStart){if(preparingRun)finishPreparation(-1,QProcess::CrashExit);else finishTask(-1,QProcess::CrashExit);}
  refreshJobActions();
 });
 connect(&job,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),this,[this](int code,QProcess::ExitStatus status){
  const auto remaining=job.readAllStandardOutput();
  if(!preparingRun)appendProcessOutput(pendingStdout,remaining,true);
  appendProcessOutput(pendingStderr,job.readAllStandardError(),true);
  if(preparingRun){finishPreparation(code,status);return;}
  appendLog(QString(uiText("任务结束：exit=%1，status=%2")).arg(code).arg(int(status)));finishTask(code,status);

 });
 connect(cad,&CadSession::output,this,&MainWindow::appendLog);
 connect(cad,&CadSession::directEditCommitted,this,[this]{protect([this]{sync();refreshInfo();});});connect(cad,&CadSession::deleteRequested,this,[this]{protect([this]{ensureEditableGeometry();cad->call({{"command","delete_selection"}});sync();refreshInfo();});});
 connect(cad,&CadSession::modified,this,[this]{exportedExpressions.clear();cadDirty=true;mark();});
 connect(cad,&CadSession::selectionChanged,this,[this](QStringList names){inspectingGeometryMaterial=true;updatingGeometryTree=true;QSignalBlocker g(geometryTree);geometryTree->clearSelection();std::function<void(QTreeWidgetItem*)> select=[&](QTreeWidgetItem* i){if(names.contains(i->data(0,Qt::UserRole).toString())){i->setSelected(true);geometryTree->setCurrentItem(i,0,QItemSelectionModel::NoUpdate);}for(int k=0;k<i->childCount();++k)select(i->child(k));};if(geometryTree->topLevelItemCount())select(geometryTree->topLevelItem(0));updatingGeometryTree=false;{QSignalBlocker blocker(bodies);bodies->setCurrentCell(-1,-1);bodies->clearSelection();}auto rows=snapshot["bodies"].toArray();for(int i=0;i<rows.size();++i)if(names.contains(rows[i].toObject()["id"].toString())){QSignalBlocker blocker(bodies);bodies->setCurrentCell(i,0);break;}refreshInfo();});
 auto viewport=cad->findChild<NativeViewport*>();
 connect(viewport,&NativeViewport::sourceActivated,this,[this](int row,int index){protect([&]{editViewportSource(row,index);});});
 connect(viewport,&NativeViewport::sourcePicked,this,[this](int row,int ordinal){
  sourcePanel->selectItem(choices["sourceDefinition"]->currentText()=="settingsXml"?ordinal:row);
 });
 connect(cad,&CadSession::contextRequested,this,[this](QPoint p){geometryContextMenu(p,cad->selectedIds());});
 connect(cad,&CadSession::displayChanged,this,[this]{snapshot=cad->snapshot();refreshBodies();refreshInfo();mark();});
 connect(cad,&CadSession::materialsChanged,this,[this](QStringList ids,int material){if(choices["geometryMode"]->currentText()=="xml"){QSet<int> cells;for(auto b:cad->scene())if(ids.contains(b.data["id"].toString()))cells.insert(b.data["cellId"].toInt());QDomDocument doc;doc.setContent(sourceData["geometryXml"].toString());auto root=doc.documentElement();for(auto e=root.firstChildElement("cell");!e.isNull();e=e.nextSiblingElement("cell"))if(cells.contains(e.attribute("id").toInt())){e.setAttribute("material",material==0?QString("void"):QString::number(material));while(!e.firstChildElement("material").isNull())e.removeChild(e.firstChildElement("material"));}sourceData["geometryXml"]=doc.toString(2);}snapshot=cad->snapshot();refreshBodies();refreshInfo();mark();});
 connect(cad,&CadSession::connected,this,[this]{protect([this]{
  if(loadPending){pending["command"]="load";cad->setCompatibilityPython(line("freecad"));cad->call(pending);loadPending=false;pending={};}
  if(!pendingCadCommand.isEmpty()){
   auto command=pendingCadCommand;pendingCadCommand={};
   if(command.take("reset").toBool())cad->call({{"command","load"},{"document",""}});
   auto result=cad->call(command);
   if(command["command"]=="reverse"){snapshot=result;cadDirty=false;refreshBodies();exportReport->setPlainText(QString(uiText("CSG 重建完成\n几何对象 %1 个，待核查问题 %2 项。")).arg(result["bodies"].toArray().size()).arg(result["reconstruction"].toObject()["issues"].toArray().size()));}
   else {cadDirty=true;sync();}
  }
  cadDirty=false;statusBar()->showMessage(uiText("OpenCASCADE 原生工作区已就绪"));refreshJobActions();refreshInfo();
 });});
 taskBanner=new QLabel;taskBanner->setObjectName("backgroundTaskStatus");statusBar()->addPermanentWidget(taskBanner,1);
 exportProgress=new QProgressBar;
 exportProgress->setObjectName("projectExportProgress");exportProgress->setMaximumWidth(210);
 statusBar()->addPermanentWidget(exportProgress);exportProgress->hide();
 monitor.setInterval(400);connect(&monitor,&QTimer::timeout,this,&MainWindow::inspectOutput);
 newProject();defaults=config();
}
QString MainWindow::line(const QString& key)const{return fields.value(key)?fields.value(key)->text().trimmed():QString();}
QLineEdit* MainWindow::field(QFormLayout* form,QString key,QString label,QString value){auto w=new QLineEdit(value);w->setObjectName(key);fields[key]=w;form->addRow(label,w);connect(w,&QLineEdit::textChanged,this,[this]{mark();if(!loading)QTimer::singleShot(0,this,&MainWindow::refreshInfo);});return w;}
QComboBox* MainWindow::choice(QFormLayout* form,QString key,QString label,QStringList values){auto w=new QComboBox;w->setObjectName(key);w->addItems(values);choices[key]=w;form->addRow(label,w);connect(w,&QComboBox::currentTextChanged,this,[this]{mark();refreshJobActions();});return w;}
void MainWindow::mark(){if(loading)return;dirty=true;setWindowTitle(StudioAppearance::name()+" "+StudioAppearance::version()+" · "+line("name")+" *");}
void MainWindow::error(const QString& s){appendLog(uiText("错误：")+s);showRunLog();runHistory->setCurrentItem(runHistory->topLevelItem(0));QMessageBox::warning(this,"OpenMC Project Studio",StudioLanguage::diagnosticText(s));}
void MainWindow::protect(std::function<void()> fn){
 try{fn();}
 catch(const CadConversionFailure& e){
  const QString message=QString::fromUtf8(e.what());
  appendLog(uiText("错误：")+message);QMessageBox::warning(this,uiText("CAD 几何转换"),message);
 }
 catch(const Standard_Failure& e){error(QString::fromUtf8(e.GetMessageString()));}
 catch(const std::exception& e){error(QString::fromUtf8(e.what()));}
}
void MainWindow::startCad(){cad->start(line("freecad"));cad->call({{"command","fit"}});statusBar()->showMessage(uiText("OpenCASCADE原生工作区已就绪"));}
void MainWindow::refreshJobActions(){
 if(actions.isEmpty())return;bool running=job.state()!=QProcess::NotRunning;
 for(QString k:{"run","build","export","xml","geometryDebug","new","open","importProject"})actions[k]->setEnabled(!running);
 actions["stopBuild"]->setEnabled(running&&jobKind=="build");actions["stop"]->setEnabled(running&&jobKind!="build");
 bool lib=running&&!preparingRun&&jobKind=="run-library";for(QString k:{"pause","resume","step","checkpoint"})actions[k]->setEnabled(lib);
}
void MainWindow::sync(bool convert){
 if(convert)clearPreviousAssemblyFailure();
 cad->setCompatibilityPython(line("freecad"));
 if(!cad->ready()){if(cadDirty)throw std::runtime_error(uiText("CAD未连接，存在未同步修改"));return;}
 if(choices["geometryMode"]->currentText()=="csg")sourceData.remove("geometryXml");
 if(!sourceData.value("geometryXml").toString().isEmpty()){
  if(convert)throw std::runtime_error(uiText("当前输运采用原始XML。请先明确切换几何来源到csg；保留XML模式时CAD预览不会替代输运几何。"));
  if(cadDirty)throw std::runtime_error(uiText("CSG预览发生修改。请编辑原始XML后重新重建，或明确切换几何来源到csg再CAD→CSG。"));
  snapshot=cad->snapshot();refreshBodies();return;
 }
 auto old=snapshot["bodies"].toArray();for(int i=0;i<bodies->rowCount()&&i<old.size();++i){auto b=old[i].toObject();b["material"]=bodies->item(i,2)->text().toInt();old[i]=b;}
 auto current=cad->call({{"command",convert?"convert":"sync"}});auto rows=current["bodies"].toArray();QSet<int> occupied;
 for(auto b:old)if(b.toObject()["cellId"].toInt()>0)occupied.insert(b.toObject()["cellId"].toInt());
 QHash<QString,QJsonObject> byId;for(const auto& v:old){auto b=v.toObject();byId.insert(b["id"].toString(),b);}
 for(int i=0;i<rows.size();++i){auto row=rows[i].toObject();auto previous=byId.value(row["id"].toString());
  if(!previous.isEmpty()){row["material"]=previous["material"];row["cellId"]=previous["cellId"];}
  if(row["cellId"].toInt()<=0){int id=1;while(occupied.contains(id))++id;row["cellId"]=id;occupied.insert(id);}rows[i]=row;
 }
 if(choices["geometryMode"]->currentText()=="csg"&&!sourceData.value("dagmcMaterialOverrides").toObject().isEmpty()){
  QJsonObject project{{"bodies",rows},{"materials",materialPanel->items()},
                      {"cadConversionReport",sourceData.value("cadConversionReport")},
                      {"dagmcMaterialOverrides",sourceData.value("dagmcMaterialOverrides")}};
  const auto error=restoreCadVolumeMaterials(project);
  if(!error.isEmpty())throw std::runtime_error(error.toStdString());
  const auto assigned=project["bodies"].toArray();QMap<int,QStringList> changed;
  for(int i=0;i<rows.size();++i){
   const auto body=assigned[i].toObject();
   if(body["material"]!=rows[i].toObject()["material"])changed[body["material"].toInt()]<<body["id"].toString();
  }
  sourceData.remove("dagmcMaterialOverrides");
  for(auto it=changed.cbegin();it!=changed.cend();++it)cad->setMaterial(it.value(),it.key());
  rows=assigned;
 }
 current["bodies"]=rows;snapshot=current;cadDirty=false;refreshBodies();refreshInfo();mark();
 if(convert){
  QJsonArray failures;
  for(auto value:rows){
   const auto body=value.toObject();const auto reason=body["error"].toString();
   if(body["role"]!="profile"&&!reason.isEmpty())failures.append(cadFailedBody(body,reason));
  }
  if(!failures.isEmpty())showAssemblyConversionFailure({{"format","CAD → CSG（GEOUNED）"},{"failedBodies",failures},
                                                       {"error",uiText("GEOUNED 转换遇到问题，请在左侧查看对应栅元和原因。")}});
 }
}
void MainWindow::refreshBodies(){
 QSignalBlocker blocker(bodies);auto rows=snapshot["bodies"].toArray();bodies->setRowCount(rows.size());
 for(int i=0;i<rows.size();++i){auto b=rows[i].toObject();if(b["cellId"].toInt()<=0)b["cellId"]=i+1;rows[i]=b;
  QStringList cells{QString::number(b["cellId"].toInt()),b["label"].toString(),QString::number(b["material"].toInt()),b["preview"].toBool()?uiText("原始XML预览"):b.contains("csg")?uiText("可转换"):b["error"].toString()};
  for(int c=0;c<4;++c){auto item=new QTableWidgetItem(cells[c]);if(c!=2||b["preview"].toBool())item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);if(c==3)item->setToolTip(cells[c]);bodies->setItem(i,c,item);}
 }snapshot["bodies"]=rows;if(openProgress)openProgress(uiText("建立几何树和装配层级"),0,0);refreshGeometryTree();if(choices["worldAuto"]->currentText()=="true"&&!cad->scene().isEmpty()){auto center=vectorText(line("worldCenter"),3);double radius=line("world").toDouble(),required=0;for(const auto& body:cad->scene()){auto box=CadModel::bounds(body,.1);if(box.size()!=6)continue;bool finite=true;for(auto value:box)finite&=std::isfinite(value.toDouble());if(!finite)continue;double sum=0;for(int i=0;i<3;++i)sum+=std::pow(qMax(std::abs(box[i].toDouble()-center[i].toDouble()),std::abs(box[i+3].toDouble()-center[i].toDouble())),2);required=qMax(required,std::sqrt(sum));}if(required>=radius){QSignalBlocker guard(fields["world"]);fields["world"]->setText(QString::number(required*1.05,'g',14));}}
}
QJsonObject MainWindow::config(){
 QJsonObject o=snapshot;o["schema"]=1;o["application"]="OpenMCStudio";o["version"]=StudioAppearance::version();o["neutronics"]=neutronics->value();saveToolOptions(o);
 for(auto it=fields.begin();it!=fields.end();++it)o[it.key()]=it.value()->text();for(auto it=choices.begin();it!=choices.end();++it)o[it.key()]=it.value()->currentText();
 for(QString k:{"particles","batches","inactive","seed","threads","maxPreviewCells"}){bool ok;auto n=line(k).toLongLong(&ok);if(!ok||n<0||n>2147483647)throw std::runtime_error((k+uiText("：整数范围0..2147483647")).toStdString());o[k]=double(n);}if(o["threads"].toInt()<1)throw std::runtime_error(uiText("线程数必须为正整数"));
 for(QString k:{"world","energy"}){bool ok;double n=line(k).toDouble(&ok);if(!ok||!std::isfinite(n)||n<=0)throw std::runtime_error((k+uiText("需要正数")).toStdString());o[k]=n;}
 for(QString k:{"source","direction","mesh","lower","upper","worldCenter"})o[k]=vectorText(line(k),3);
 auto direction=o["direction"].toArray();double norm=0;for(auto v:direction)norm+=v.toDouble()*v.toDouble();if(norm<=0)throw std::runtime_error(uiText("方向向量不能为零"));for(int i=0;i<3;++i)direction[i]=direction[i].toDouble()/std::sqrt(norm);o["direction"]=direction;
 o["directional"]=choices["angular"]->currentText()=="directional";
 for(QString key:{"photonTransport","preserveImportedSource"})o[key]=choices[key]->currentText()=="true";
 QJsonParseError settingsError;auto settingsDoc=QJsonDocument::fromJson(line("settingsOverrides").toUtf8(),&settingsError);if(settingsError.error!=QJsonParseError::NoError||!settingsDoc.isObject())throw std::runtime_error(uiText("高级Settings需要JSON对象"));o["settingsOverrides"]=settingsDoc.object();o["sources"]=sourcePanel->items();o["materials"]=materialPanel->items();o["tallies"]=tallyPanel->items();o["scores"]=parseConfigurationList(line("scores"));
 o["energyBins"]=line("energyBins").isEmpty()?QJsonArray{}:vectorText(line("energyBins"),line("energyBins").split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts).size());
 auto rows=snapshot["bodies"].toArray();for(int i=0;i<rows.size();++i){auto b=rows[i].toObject();bool ok;int id=bodies->item(i,2)->text().toInt(&ok);if(!ok||id<0)throw std::runtime_error(uiText("材料ID应为非负整数"));b["material"]=id;rows[i]=b;}o["bodies"]=rows;
 for(auto it=sourceData.begin();it!=sourceData.end();++it)o[it.key()]=it.value();
 if(choices["geometryMode"]->currentText()!="xml")o.remove("geometryXml");
 return o;
}
void MainWindow::apply(const QJsonObject& o,const QJsonObject* restoredScene){
 lastResultFile.clear();if(resultsPanel)delete resultsPanel.data();
 loading=true;loadToolOptions(o);neutronics->setValue(o.value("neutronics").toObject());
 loading=true;for(auto it=fields.begin();it!=fields.end();++it)if(o.contains(it.key())){auto v=o[it.key()];it.value()->setText(v.isArray()?vectorString(v.toArray()):v.isDouble()?QString::number(v.toDouble(),'g',16):v.isObject()?QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact)):v.toString());}
 for(auto it=choices.begin();it!=choices.end();++it)if(o.contains(it.key()))it.value()->setCurrentText(o[it.key()].isBool()?(o[it.key()].toBool()?"true":"false"):o[it.key()].toString());
 auto sourceMode=o["sourceDefinition"].toString(o["preserveImportedSource"].toBool()?"settingsXml":o["sources"].toArray().isEmpty()?"basic":"sources");sourcePanel->setItems(sourceMode=="basic"?QJsonArray{legacyPointSource(o)}:o["sources"].toArray());const auto format=o["cadExportFormat"].toString();choices["cadExportFormat"]->setCurrentText(choices["cadExportFormat"]->findText(format)>=0?format:QStringLiteral("openmc_xml"));choices["sourceDefinition"]->setCurrentText(sourceMode=="basic"?"sources":sourceMode);materialPanel->setItems(o["materials"].toArray());materials->setPlainText(QJsonDocument(materialPanel->items()).toJson());
 tallyPanel->setItems(o.contains("tallies")?o["tallies"].toArray():legacyTally(o));
 if(o["scores"].isArray()){QStringList s;for(auto value:o["scores"].toArray())s<<value.toString();fields["scores"]->setText(s.join(","));}
 snapshot=restoredScene?*restoredScene:o;sourceData={};for(QString key:{"geometryXml","materialsXml","talliesXml","plotsXml","settingsXml","dagmcMaterialOverrides","cadConversionReport","inactiveSources","geometryImportReport","originalGeometryXml","archiveImport","rawGeometryIndex","geometryOriginalFile","conversionCheckReport","cadImportReport"})if(o.contains(key))sourceData[key]=o[key];
 if(sourceData.contains("conversionCheckReport")){showConversionResults(sourceData["conversionCheckReport"].toObject());conversionSummary->setText(uiText("上次保存的检查结果；修改几何或路线后需重新检查。"));}else{conversionResults->clear();conversionSummary->setText(uiText("尚未检查。选择快速预检或实际试转。"));}
 if(sourceMode=="basic"&&!o["sources"].toArray().isEmpty())sourceData["inactiveSources"]=o["sources"];
 const bool rebuildingCsg=restoredScene && o["geometryMode"]=="xml" && !o["geometryXml"].toString().isEmpty();
 if(rebuildingCsg){QSignalBlocker guard(bodies);bodies->setRowCount(0);}else refreshBodies();
 loading=false;dirty=false;cadDirty=false;setWindowTitle(StudioAppearance::name()+" "+StudioAppearance::version()+" · "+line("name"));
 if(!rebuildingCsg)refreshInfo();refreshJobActions();
}
void MainWindow::newProject(){
 if(!defaults.isEmpty()){auto base=defaults;for(QString k:{"freecad","dagmcPython","distro","python","openmc","crossSections","openmcSource","openmcBuild"})base[k]=line(k);base["backend"]=choices["backend"]->currentText();apply(base);}
 if(cad->ready())cad->call({{"command","load"},{"document",""}});
 pending={};pendingCadCommand={};loadPending=false;projectPath.clear();exportPath.clear();activeDirectory.clear();sourceData={};snapshot={{"document",""},{"bodies",QJsonArray{}}};exportedExpressions.clear();filePreview->setCurrentIndex(0);progress->setValue(0);materialInfo->display({});tallyInfo->display({});exportReport->clear();conversionResults->clear();conversionSummary->setText(uiText("尚未检查。按几何页的CAD导出方式进行预检或实际试转。"));
 loading=true;choices["cadExportFormat"]->setCurrentText("openmc_xml");fields["name"]->setText("Untitled");fields["output"]->clear();choices["geometryMode"]->setCurrentText("csg");choices["preserveImportedSource"]->setCurrentText("false");sourcePanel->setItems({legacyPointSource({})});choices["sourceDefinition"]->setCurrentText("sources");materialPanel->setItems({});tallyPanel->setItems({});materials->setPlainText("[]");refreshBodies();projectFile->clear();loading=false;dirty=false;cadDirty=false;setWindowTitle(StudioAppearance::name()+" "+StudioAppearance::version()+" · Untitled");refreshRunHistory(false);refreshInfo();
}
bool MainWindow::save(bool as){
 QString path=projectPath;
 if(as||path.isEmpty()){
  QFileDialog dialog(this,as?uiText("工程另存为"):uiText("保存工程"),projectPath,"OpenMC Studio (*.omcp)");
  dialog.setAcceptMode(QFileDialog::AcceptSave);
  dialog.setDefaultSuffix("omcp");
  if(dialog.exec()!=QDialog::Accepted)return false;
  path=dialog.selectedFiles().value(0);
  if(path.isEmpty())return false;
  if(!path.endsWith(".omcp",Qt::CaseInsensitive)){
   path+=".omcp";
   if(QFileInfo::exists(path)&&QMessageBox::question(this,uiText("覆盖工程"),QDir::toNativeSeparators(path)+uiText(" 已存在。是否覆盖？"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return false;
  }
 }
 sync();auto o=config();
 writeFile(path,QJsonDocument(o).toJson());projectPath=path;projectFile->setText(path);dirty=false;setWindowTitle(StudioAppearance::name()+" "+StudioAppearance::version()+" · "+line("name"));return true;
}
bool MainWindow::maybeSave(){if(!dirty)return true;auto a=QMessageBox::question(this,uiText("未保存的工程"),uiText("保存当前工程修改？"),QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);return a==QMessageBox::Save?save():a==QMessageBox::Discard;}
void MainWindow::primitive(const QString& shape){
 if(choices["geometryMode"]->currentText()!="csg")throw std::runtime_error(uiText("请先切换到csg几何来源，新建基本体才参与CAD工程"));
 if(!cad->ready())throw std::runtime_error(uiText("请先启动CAD"));QDialog d(this);d.setWindowTitle(uiText("创建 ")+shape+" · mm");auto f=new QFormLayout(&d);auto size=new QLineEdit(shape=="Box"?"100,100,100":shape=="Sphere"?"50":shape=="Cylinder"?"30,100":"30,10,100");auto position=new QLineEdit("0,0,0");f->addRow(shape=="Box"?uiText("长宽高"):shape=="Sphere"?uiText("半径"):shape=="Cylinder"?uiText("半径、高度"):uiText("底/顶半径、高度"),size);f->addRow(uiText("位置x,y,z"),position);auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);f->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);if(d.exec()!=QDialog::Accepted)return;
 auto values=vectorText(size->text(),shape=="Sphere"?1:shape=="Cylinder"?2:3);for(auto v:values)if(v.toDouble()<=0)throw std::runtime_error(uiText("尺寸须为正数"));cad->call({{"command","primitive"},{"shape",shape},{"values",values},{"position",vectorText(position->text(),3)}});cadDirty=true;sync();
}
void MainWindow::importCad(const QString& filename){
 QString path=filename;if(path.isEmpty())path=QFileDialog::getOpenFileName(this,uiText("导入STEP / CAD"),{},"CAD (*.step *.stp *.brep *.FCStd)");if(path.isEmpty())return;
 bool reset=choices["geometryMode"]->currentText()!="csg";
 if(reset&&QMessageBox::question(this,uiText("切换几何来源"),uiText("导入CAD将替换当前XML/DAGMC的几何来源。继续？"))!=QMessageBox::Yes)return;
 QJsonObject cmd{{"command","import"},{"path",path},{"replace",reset}};
 cad->setCompatibilityPython(line("freecad"));auto result=cad->call(cmd);
 sourceData.remove("geometryXml");sourceData["cadImportReport"]=result["importReport"];choices["geometryMode"]->setCurrentText("csg");cadDirty=true;sync();const auto imported=result["importReport"].toObject();
 exportReport->setPlainText(QString(uiText("CAD 已导入，当前工程共 %1 个几何对象。\n空几何 %2 个，拓扑警告 %3 个，显示警告 %4 个。")).arg(result["bodies"].toArray().size()).arg(imported["emptyParts"].toArray().size()).arg(imported["invalidParts"].toArray().size()).arg(imported["meshWarnings"].toArray().size()));mark();
}
void MainWindow::importGeometry(const QString& filename){
 if(filename.isEmpty())chooseGeometryImport(GeometryFilter::Xml);
 else importExternalGeometry(filename);
}
void MainWindow::reconstruct(){
 const auto xml=sourceData.value("geometryXml").toString();if(xml.isEmpty())throw std::runtime_error(uiText("请先导入CSG XML"));
 if(openProgress)openProgress(uiText("加载或重建 CSG 曲面"),0,0);
 buildCsgDisplay();indexCsgGeometry(xml);
}
void MainWindow::indexCsgGeometry(const QString& xml){
 QDomDocument document;document.setContent(xml);auto root=document.documentElement();
 QJsonArray cells,surfaces;for(auto node=root.firstChildElement();!node.isNull();node=node.nextSiblingElement()){QJsonObject attributes;auto map=node.attributes();for(int i=0;i<map.size();++i)attributes[map.item(i).nodeName()]=map.item(i).nodeValue();QDomDocument fragment;fragment.appendChild(fragment.importNode(node,true));attributes["xml"]=fragment.toString();if(node.tagName()=="cell")cells.append(attributes);else if(node.tagName()=="surface")surfaces.append(attributes);}
 sourceData["rawGeometryIndex"]=QJsonObject{{"cells",cells},{"surfaces",surfaces}};snapshot=cad->snapshot();cadDirty=false;refreshBodies();
}
void MainWindow::editGeometryXml(){
 if(sourceData.value("geometryXml").toString().isEmpty())throw std::runtime_error(uiText("当前没有原始CSG XML"));QDialog d(this);d.setWindowTitle(uiText("编辑原始CSG XML（保留编号与层级）"));d.resize(900,700);auto layout=new QVBoxLayout(&d);auto text=new QPlainTextEdit(sourceData.value("geometryXml").toString());layout->addWidget(text);auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);if(d.exec()!=QDialog::Accepted)return;
 QDomDocument doc;QString message;int row,column;auto bytes=text->toPlainText().toUtf8();if(bytes.toUpper().contains("<!DOCTYPE")||bytes.toUpper().contains("<!ENTITY")||!doc.setContent(bytes,&message,&row,&column)||doc.documentElement().tagName()!="geometry")throw std::runtime_error(uiText("CSG XML格式错误"));sourceData["geometryXml"]=text->toPlainText();cadDirty=false;reconstruct();mark();
}
bool MainWindow::importExisting(const QString& selection){
 auto path=selection;if(path.isEmpty())path=QFileDialog::getExistingDirectory(this,uiText("选择已有OpenMC工程目录"));if(path.isEmpty())return false;QString model=QFileInfo(path).isDir()?QDir(path).filePath("model.xml"):path;QJsonObject data;
 if(QFileInfo::exists(model))data=XmlImport::read(model);
 if(QFileInfo(path).isDir())for(auto pair:QList<QPair<QString,QString>>{{"materials.xml","materials"},{"tallies.xml","tallies"},{"settings.xml","settingsXml"},{"geometry.xml","geometryXml"},{"plots.xml","plotsXml"}}){auto p=QDir(path).filePath(pair.first);if(!data.contains(pair.second)&&QFileInfo::exists(p)){auto fragment=XmlImport::read(p);for(auto it=fragment.begin();it!=fragment.end();++it)if(!data.contains(it.key()))data[it.key()]=it.value();}}
 if(!data.contains("geometryXml"))throw std::runtime_error(uiText("工程未找到geometry.xml / model.xml中的CSG几何"));if(!maybeSave())return false;newProject();materialPanel->setItems(data["materials"].toArray());tallyPanel->setItems(data["tallies"].toArray());for(QString key:{"geometryXml","materialsXml","talliesXml","plotsXml"})if(data.contains(key))sourceData[key]=data[key];sourceData["geometryOriginalFile"]=QFileInfo::exists(model)?model:QDir(path).filePath("geometry.xml");
 if(data.contains("crossSections"))fields["crossSections"]->setText(choices["backend"]->currentText()=="WSL"?toWslPath(data["crossSections"].toString()):data["crossSections"].toString());if(data.contains("settingsXml")){
  auto imported=neutronics->value();imported["normalizeSourceWeights"]=false;imported["variance"]=QJsonObject{{"mode","inherit"}};neutronics->setValue(imported);
  sourceData["settingsXml"]=data["settingsXml"];QDomDocument doc;doc.setContent(data["settingsXml"].toString());auto settings=doc.documentElement();
  for(QString key:{"particles","batches","inactive","seed"})if(!settings.firstChildElement(key).isNull())fields[key]->setText(settings.firstChildElement(key).text());
  auto mode=settings.firstChildElement("run_mode").text();choices["mode"]->setCurrentText(mode.isEmpty()?"eigenvalue":mode);
  auto photon=settings.firstChildElement("photon_transport").text();if(!photon.isEmpty())choices["photonTransport"]->setCurrentText(photon=="true"||photon=="1"?"true":"false");auto source=settings.firstChildElement("source");if(source.attribute("particle")=="photon")choices["particle"]->setCurrentText("photon");
  choices["preserveImportedSource"]->setCurrentText("true");choices["sourceDefinition"]->setCurrentText("settingsXml");
 }
 choices["geometryMode"]->setCurrentText("xml");fields["name"]->setText(QFileInfo(path).fileName());reconstruct();if(data["settingsXml"].toString().contains(QRegularExpression("<source[\\s>]"))){QTemporaryFile temp;temp.setFileTemplate(QDir::tempPath()+"/omcps_sources_XXXXXX.xml");if(temp.open()){temp.write(data["settingsXml"].toString().toUtf8());temp.flush();sourcePanel->setItems(importSourceConfig(temp.fileName()));choices["sourceDefinition"]->setCurrentText("settingsXml");}}mark();refreshInfo();return true;
}
void MainWindow::editViewportSource(int row,int ordinal){
 const bool settingsMode=choices["sourceDefinition"]->currentText()=="settingsXml";
 auto rows=sourcePanel->items();
 if(!settingsMode&&(row<0||row>=rows.size()))return;
 auto entry=settingsMode?QJsonObject{}:rows.at(row).toObject();
 tabs->setCurrentWidget(sourcePanel);
 if(!settingsMode&&(!entry.contains("xml")||ordinal<0)){sourcePanel->editItem(row);return;}
 // A single list entry can wrap several <source> elements, possibly with meshes.
 const auto xmlText=settingsMode?sourceData["settingsXml"].toString():entry["xml"].toString();
 QDomDocument doc;if(!doc.setContent(xmlText))return;
 auto root=doc.documentElement();if(root.tagName()=="model")root=root.firstChildElement("settings");
 auto node=root.tagName()=="source"?root:root.firstChildElement("source");
 for(int i=0;i<ordinal&&!node.isNull();++i)node=node.nextSiblingElement("source");
 if(ordinal<0||node.isNull())return;
 auto entries=sourcesFromXml(xmlText,settingsMode?QString("Settings"):entry["name"].toString());
 if(!settingsMode&&entries.size()==1){sourcePanel->editItem(row);return;}
 QJsonObject value=entries.at(ordinal).toObject();
 QDomDocument fragment;fragment.appendChild(fragment.importNode(node,true));value["xml"]=fragment.toString(2);
 if(!editSourceConfig(this,value))return;
 QDomDocument edited;auto xml=value["xml"].toString();
 if(xml.contains("<!DOCTYPE",Qt::CaseInsensitive)||!edited.setContent(xml)||edited.documentElement().tagName()!="source")
  throw std::runtime_error(uiText("此处需要一个完整的 <source> 元素。"));
 node.parentNode().replaceChild(doc.importNode(edited.documentElement(),true),node);
 const QString settings=doc.toString(2);
 if(settingsMode){sourceData["settingsXml"]=settings;sourcePanel->setItems(sourcesFromXml(settings,"Settings"));sourcePanel->selectItem(ordinal);}
 else{entry["xml"]=settings;rows[row]=entry;sourcePanel->setItems(rows);sourcePanel->selectItem(row);}
 mark();refreshInfo();
}
void MainWindow::refreshSources(){
 if(!showSources||!sourcePreviewInfo||!sourceResultTools||loading)return;
 auto mode=sourceResultTools->transportSourceMode();
 QJsonArray sources;
 if(mode=="bank"||mode=="tokamak"||mode=="plasmaMesh")sources.append(QJsonObject{{"name",uiText("输运源")},{"type",mode}});
 else if(choices["sourceDefinition"]->currentText()=="settingsXml"){
  const auto xml=sourceData.value("settingsXml").toString();
  if(!xml.isEmpty())sources.append(QJsonObject{{"name",uiText("Settings 粒子源")},{"xml",xml}});
 }else sources=sourcePanel->items();
 if(sources==previewedSources&&sourceVisibility==showSources->isChecked())return;
 if(sources!=previewedSources){sourcePreview=buildSourcePreview(sources);previewedSources=sources;}
 sourceVisibility=showSources->isChecked();
 cad->findChild<NativeViewport*>()->setSourcePreview(sourcePreview,sourceVisibility);
 const QString count=sourceVisibility?QString(uiText("CAD 中显示 %1 个源形状")).arg(sourcePreview.graphics.size()):QString(uiText("CAD 粒子源显示已关闭"));
 auto detail=sourcePreview.notes.join("\n");showSources->setToolTip(count+(detail.isEmpty()?QString():"\n"+detail));
 sourcePreviewInfo->setText(count+(sourcePreview.notes.isEmpty()?QString():"\n"+sourcePreview.notes.first()));
 sourcePreviewInfo->setToolTip(detail);
}
void MainWindow::refreshInfo(){
 refreshSources();
 if(!geometryInfo)return;showGeometryDetails();auto rows=snapshot["bodies"].toArray();int selected=bodies->currentRow();QJsonArray objects;
 for(int i=0;i<rows.size();++i){if(selected>=0&&selected!=i)continue;auto o=rows[i].toObject();int material=bodies->item(i,2)?bodies->item(i,2)->text().toInt():o["material"].toInt();QJsonObject info{{uiText("栅元编号"),o["cellId"]},{uiText("名称"),o["label"]},{uiText("材料编号"),material},{uiText("包围盒_cm"),o["bounds"]},{uiText("来源"),o["preview"].toBool()?uiText("原始XML的有界CAD预览"):uiText("CAD建模")}};for(auto pair:QList<QPair<QString,QString>>{{"volume_cm3",uiText("体积_cm3")},{"area_cm2",uiText("表面积_cm2")},{"instancePath",uiText("实例路径")}})if(o.contains(pair.first))info[pair.second]=o[pair.first];if(!o["preview"].toBool()&&o.contains("error"))info[uiText("转换提示")]=o["error"];objects.append(info);}
 geometryInfo->setPlainText(QString::fromUtf8(QJsonDocument(objects).toJson(QJsonDocument::Indented)));
 QString materialKey;
 if(inspectingGeometryMaterial){
  if(selected>=0 && selected<rows.size()){
   auto item=bodies->item(selected,2);
   materialKey=item?item->text():QString::number(rows[selected].toObject()["material"].toInt());
  }else if(auto item=geometryTree->currentItem();item && item->isSelected() && item->data(0,Qt::UserRole+4).isValid()){
   materialKey=item->text(2);
  }
 }
 if(materialKey.isEmpty())materialInfo->display(materialPanel->displayedItem());
 else{
  bool numbered=false;const int id=materialKey.toInt(&numbered);
  QJsonObject material;
  if(numbered && id>0){
   for(const auto& entry:materialPanel->items())if(entry.toObject()["id"].toInt()==id){material=entry.toObject();break;}
  }
  QString note;
  if(material.isEmpty()){
   if(materialKey=="void" || materialKey=="0")note=uiText("所选几何为空区");
   else if(numbered)note=QString(uiText("材料 #%1 尚未加载到工程")).arg(id);
   else note=uiText("栅元填充定义　")+materialKey;
  }
  materialInfo->display(material,note);
 }
 QString text=uiText("工程：")+line("name")+"\n"+line("description")+uiText("\n\n几何来源：")+choices["geometryMode"]->currentText()+uiText("\n显示实体：")+QString::number(rows.size())+uiText("\n材料：")+QString::number(materialPanel->items().size())+"\nTally："+QString::number(tallyPanel->items().size());
 if(!cad->csgDisplayData().isEmpty()){auto display=cad->csgDisplayData();text+=uiText("\nCSG逐曲面重建：")+QString::number(display["sampledCells"].toInt())+uiText(" 个材料栅元 / ")+QString::number(display["renderedInstances"].toInt())+uiText(" 个实例\n三角形：")+QString::number(display["triangles"].toInt())+uiText("\n未解决实例：")+QString::number(display["unresolvedCount"].toInt())+uiText("\n原始XML完整保留。");}text+=uiText("\n\n实际源方式：")+choices["sourceDefinition"]->currentText()+uiText("\n工程源数量：")+QString::number(sourcePanel->items().size());if(choices["sourceDefinition"]->currentText()=="sources")for(auto v:sourcePanel->items()){auto source=v.toObject();text+=uiText("\n源：")+source["name"].toString()+"\n"+QString::fromUtf8(QJsonDocument(source).toJson(QJsonDocument::Indented));}else text+=uiText("\n保留已导入 settings.xml 中的源定义。");
 if(choices["preserveImportedSource"]->currentText()=="true")text+=uiText("\n采用导入settings.xml中的完整source定义");
 text+=uiText("\n\n运行\n")+line("batches")+uiText(" 批 × ")+line("particles")+uiText(" 粒子\n引擎：")+choices["engine"]->currentText()+uiText("\n\n可通过上方列表选择几何、材料、源设置、tally或生成脚本。");if(filePreview->currentIndex()==0)description->setPlainText(text);else refreshPreview();
}
void MainWindow::refreshPreview(){
 const QString preview=filePreview->currentData().toString();
 const QString name=filePreview->currentText();if(preview=="projectSummary")return;
 auto archive=sourceData["archiveImport"].toObject();
 if(preview=="archiveManifest"){
  QStringList lines;for(auto value:archive["inventory"].toArray()){auto entry=value.toObject();lines<<QString("%1 B · CRC32 %2 · %3").arg(entry["size"].toDouble(),0,'f',0).arg(entry["crc32"].toString(),entry["path"].toString());}description->setPlainText(lines.isEmpty()?uiText("当前工程未导入ZIP清单。"):lines.join('\n'));return;
 }
 if(preview=="archiveReport"){
  if(archive.isEmpty()){description->setPlainText(uiText("当前工程未导入ZIP解析报告。"));return;}archive.remove("inventory");archive.remove("geometryIndex");archive.remove("sections");description->setPlainText(QString::fromUtf8(QJsonDocument(archive).toJson()));return;
 }
 if(archive["auxiliary"].toObject().contains(name)){description->setPlainText(QString::fromUtf8(QJsonDocument(archive["auxiliary"].toObject()[name].toObject()).toJson()));return;}
 // Imported primary inputs are available before any export and must not be
 // shadowed by files belonging to an older export in the default output folder.
 QString key=name;key.replace(".xml","Xml");if(activeDirectory.isEmpty()&&sourceData.contains(key)){description->setPlainText(sourceData[key].toString());return;}
 QString folder=activeDirectory.isEmpty()?line("output"):activeDirectory;QFile f(QDir(folder).filePath(name));if(f.open(QIODevice::ReadOnly)){QString text=QString::fromUtf8(f.read(300000));if(f.size()>300000)text+=uiText("\n[显示已截断；完整内容保存在文件中]");description->setPlainText(text);}else if(sourceData.contains(key))description->setPlainText(sourceData[key].toString());else description->setPlainText(uiText("尚未生成此文件。请先导出或生成XML。"));
}
void MainWindow::exportTo(const QString& folder){
 if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("当前任务未结束"));if(cad->isEditing())throw std::runtime_error(uiText("请先应用或取消直接编辑预览，再导出工程。"));
 if(choices["geometryMode"]->currentText()=="csg"&&sourceData.contains("geometryXml")){sourceData.remove("geometryXml");for(auto value:snapshot["bodies"].toArray())if(value.toObject()["preview"].toBool()){cadDirty=true;break;}}
 sync();for(const auto& body:cad->scene())if(body.data.contains("materialUnresolved"))throw std::runtime_error(uiText("导入的H5M材料只有标签，请先为所有未解析体指定材料或明确指定为空区。"));auto interference=QJsonObject{{"state","runtime_geometry_check_required"},{"method","Original transport definition retained; CAD overlap test does not apply"}};auto cfg=config();cfg["interferenceCheck"]=interference;QString mode=cfg["geometryMode"].toString();
 QJsonObject editableCad;
 if(mode=="csg"){
  exportCadGeometry(QDir(folder).filePath("cad_geometry"));
  cfg=config();cfg.remove("h5m");
  cfg["interferenceCheck"]=sourceData["cadConversionReport"].toObject()["interferenceCheck"];
  if(cfg["cadExportFormat"]=="dagmc_h5m"){
   editableCad=cfg;cfg["geometryMode"]="dagmc";cfg["h5m"]=QDir(folder).filePath("cad_geometry/geometry.h5m");
  }
 }
 writeRunFiles(folder,cfg,{},editableCad);
 exportPath=folder;fields["output"]->setText(folder);exportReport->setPlainText(uiText("工程文件已写入：")+folder+uiText("\n正在校验模型并生成 OpenMC XML。"));infoTabs->setCurrentWidget(exportReport);
 // Remove stale success metadata without touching historical statepoints.
 writeFile(QDir(folder).filePath("export-report.json"),QJsonDocument(QJsonObject{{"state","pending"}}).toJson());
}
bool MainWindow::generate(const QString& destination){auto folder=destination.isEmpty()?QFileDialog::getExistingDirectory(this,uiText("选择导出完整OpenMC工程的位置"),exportPath):destination;if(folder.isEmpty())return false;
 const QDir target(folder);
 const QStringList existing=target.entryList({"project.json","project.omcp","model.py","model.xml","geometry.xml","settings.xml","materials.xml","tallies.xml","geometry.h5m"},QDir::Files);
 if(!existing.isEmpty()&&QMessageBox::question(this,uiText("覆盖生成文件"),uiText("覆盖所选目录的生成脚本、配置和 XML？历史输运结果会保留。"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return false;
 if(job.state()!=QProcess::NotRunning||preparingRun)throw std::runtime_error(uiText("请先结束当前任务"));
 QDir dir(folder);if(!dir.mkpath("."))throw std::runtime_error(uiText("无法创建导出目录"));
 auto lock=std::make_unique<QLockFile>(dir.filePath(".omcp-export.lock"));
 if(!lock->tryLock())throw std::runtime_error(uiText("目标目录正在被另一个导出任务使用"));
 jobKind="export";exportLock=std::move(lock);
 try{stageTask("export",dir.absolutePath(),{"model.py"},false);}
 catch(...){exportLock.reset();throw;}
 exportPath=dir.absolutePath();fields["output"]->setText(exportPath);
 return true;
}
void MainWindow::run(bool execute){runTask(execute?"run":"export");}

void MainWindow::launch(const QStringList& args,const QString& directory,const QJsonObject& environment){
 if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("已有任务运行"));gracefulStopRequested=false;stopRequested=false;jobToken=QUuid::createUuid().toString(QUuid::Id128);jobRecord=staged.filePath(jobToken+".json");jobBackend=environment["backend"].toString(choices["backend"]->currentText()); 
#ifndef Q_OS_WIN
 jobBackend="Native";
#endif
 jobDistro=environment["distro"].toString(line("distro"));jobPython=environment["python"].toString(line("python"));activeDirectory=directory;
 QFile wrapper(":/scripts/job_wrapper.py");wrapper.open(QIODevice::ReadOnly);auto path=staged.filePath("job_wrapper.py");writeFile(path,wrapper.readAll());
 QStringList wrapped{jobBackend=="WSL"?toWslPath(path):path,jobToken,jobBackend=="WSL"?toWslPath(jobRecord):jobRecord};wrapped.append(args);
 auto env=QProcessEnvironment::systemEnvironment();auto executable=environment["openmc"].toString(line("openmc")),xs=environment["crossSections"].toString(line("crossSections"));env.insert("OMCP_OPENMC",executable);
 writeFile(QDir(directory).filePath("control.json"),QJsonDocument(QJsonObject{{"action","run"}}).toJson());writeFile(QDir(directory).filePath("engine-status.json"),QJsonDocument(QJsonObject{{"state","starting"},{"batch",0}}).toJson());
 if(jobBackend=="WSL"){
  QString cmd="cd "+shellQuote(toWslPath(directory))+" && export PATH="+shellQuote(QFileInfo(executable).path())+":\"$PATH\"";if(!xs.isEmpty())cmd+=" && export OPENMC_CROSS_SECTIONS="+shellQuote(xs);cmd+=" && export OMCP_OPENMC="+shellQuote(executable)+" && exec "+shellQuote(jobPython);for(auto arg:wrapped)cmd+=" "+shellQuote(arg);auto wslEnv=QProcessEnvironment::systemEnvironment();wslEnv.insert("WSL_UTF8","1");job.setProcessEnvironment(wslEnv);job.setWorkingDirectory(QDir::tempPath());job.start("wsl.exe",{"-d",jobDistro,"--exec","bash","-lc",cmd});
 }else {env.insert("PATH",QFileInfo(executable).absolutePath()+QDir::listSeparator()+env.value("PATH"));if(!xs.isEmpty())env.insert("OPENMC_CROSS_SECTIONS",xs);job.setProcessEnvironment(env);job.setWorkingDirectory(directory);job.start(jobPython,wrapped);}
 previewReportSize=-1;previewReportTime={};taskClock.start();showTaskPhase(uiText("启动 OpenMC 环境"));monitor.start();refreshJobActions();statusBar()->showMessage(uiText("后台任务已提交"));appendLog(uiText("启动：")+args.join(" "));
}
void MainWindow::inspectOutput(){
 if(jobKind=="build"||activeDirectory.isEmpty())return;
 QDir folder(activeDirectory);auto state=readLiveStatus(folder.filePath("engine-status.json"));
 if(!state.isEmpty() && job.state()!=QProcess::NotRunning){
  const auto key=state["state"].toString();
  static const QHash<QString,QString> phases{{"starting",uiText("启动 OpenMC 环境")},{"building_model",uiText("构建 OpenMC 模型")},{"initializing",uiText("初始化输运与核数据")},{"preflight",uiText("检查核数据与模型")},{"running",uiText("OpenMC 输运")},{"paused",uiText("已在批次边界暂停")},{"writing_results",uiText("写入 statepoint")},{"postprocessing",uiText("读取结果与统计量")},{"checking_windows",uiText("校验生成的权窗")},{"neutron_transport",uiText("中子输运")},{"activation",uiText("活化")},{"decay_photon_transport",uiText("衰变光子输运")},{"tool",uiText("运行计算工具")}};
  QString label=state["phase"].toString(phases.value(key,key));
  const auto writing=state["writing"].toString();
  if(!writing.isEmpty()){QFileInfo artifact(folder.filePath(writing));if(artifact.exists())label+=QString(uiText(" · 已写 %1 MiB")).arg(artifact.size()/1048576.,0,'f',1);}
  if(state.contains("stage"))label+=QString(uiText(" · 阶段 %1/%2")).arg(state["stage"].toInt()).arg(state["stages"].toInt());
  if(key=="running"||key=="paused")showTaskPhase(label,state["batch"].toInt(),state["batches"].toInt());
  else if(key!="finished"&&key!="failed"&&key!="stopped")showTaskPhase(label,state["completed"].toInt(),state["total"].toInt());
 }
 if(preparingRun)return;
 QFileInfo file(folder.filePath("export-report.json"));
 if(!file.isFile()||(previewReportSize==file.size()&&previewReportTime==file.lastModified()))return;
 try{
  const auto report=readJson(file.filePath());previewReportSize=file.size();previewReportTime=file.lastModified();
  if(report["state"]!="exported")return;
  auto cells=report["cells"].toArray();
  exportReport->setPlainText(QString(uiText("OpenMC 工程已导出\n%1 个栅元 · %2 种材料 · %3 个 Tally\n输出目录  %4")).arg(cells.size()).arg(report["materials"].toArray().size()).arg(report["tallies"].toArray().size()).arg(folder.absolutePath()));
  exportedExpressions.clear();for(auto v:cells){auto c=v.toObject();if(c.contains("region"))exportedExpressions[c["id"].toInt()]=c["region"].toString();}
  if(filePreview->currentIndex()==0)filePreview->setCurrentText("geometry.xml");else refreshPreview();
 }catch(...){}
}
void MainWindow::engineControl(const QString& action){if(job.state()==QProcess::NotRunning||jobKind!="run-library")throw std::runtime_error(uiText("批次控制只用于正在运行的library引擎"));auto path=QDir(activeDirectory).filePath("control.json");QJsonObject control;try{control=readJson(path);}catch(...){}if(action=="checkpoint")control["checkpoint"]=QUuid::createUuid().toString();else control["action"]=action;writeFile(path,QJsonDocument(control).toJson());appendLog(uiText("已请求内核操作：")+action+uiText("（批次边界生效）"));}
void MainWindow::compile(){
 if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("已有任务运行"));if(line("openmcSource").isEmpty()||line("openmcBuild").isEmpty())throw std::runtime_error(uiText("请配置源码和构建目录"));
 QString driver="import subprocess\nsubprocess.run(['cmake','-S',%1,'-B',%2,'-DCMAKE_BUILD_TYPE=Release'],check=True)\nsubprocess.run(['cmake','--build',%2,'--parallel',%3],check=True)\n";
 auto literal=[](QString s){QJsonArray a{s};auto b=QJsonDocument(a).toJson(QJsonDocument::Compact);return QString::fromUtf8(b.mid(1,b.size()-2));};writeFile(staged.filePath("compile.py"),driver.arg(literal(line("openmcSource")),literal(line("openmcBuild")),literal(line("threads"))).toUtf8());jobKind="build";launch({"compile.py"},staged.path());
}
void MainWindow::stop(){
 if(job.state()==QProcess::NotRunning)return;
 stopRequested=true;
 if(preparingRun){
  showTaskPhase(uiText("正在停止工程准备"));
#ifdef Q_OS_WIN
  if(job.processId())QProcess::startDetached("taskkill",{"/PID",QString::number(job.processId()),"/T","/F"});
#else
  if(job.processId())::kill(-pid_t(job.processId()),SIGTERM);
#endif
  return;
 }
 if(jobKind=="run-library"&&!gracefulStopRequested){gracefulStopRequested=true;engineControl("stop");appendLog(uiText("已请求在批次边界保存并停止；再次点击停止可强制终止。"));return;}
 if(jobBackend=="WSL"){
  if(!QFileInfo::exists(jobRecord)){appendLog(uiText("停止请求已排队，等待任务进程建立"));auto token=jobToken;QTimer::singleShot(200,this,[this,token]{if(jobToken==token&&job.state()!=QProcess::NotRunning)stop();});return;}
  QString cancel="import json,os,pathlib,signal,sys; d=json.loads(pathlib.Path(sys.argv[1]).read_text()); pid=d['pid']; token=sys.argv[2]; command=pathlib.Path('/proc/'+str(pid)+'/cmdline').read_bytes(); assert d['token']==token and token.encode() in command; os.killpg(pid,signal.SIGTERM)";
  auto killer=new QProcess(qApp);cancellation=killer;QPointer<QPlainTextEdit> output=log;connect(killer,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),killer,[killer,output](int code,QProcess::ExitStatus){if(output)output->appendPlainText(code==0?uiText("已停止WSL任务进程组"):uiText("停止失败：")+QString::fromUtf8(killer->readAllStandardError()));killer->deleteLater();});killer->setWorkingDirectory(QDir::tempPath());killer->start("wsl.exe",{"-d",jobDistro,"--",jobPython,"-c",cancel,toWslPath(jobRecord),jobToken});return;
 }
#ifdef Q_OS_WIN
 QProcess::execute("taskkill",{"/PID",QString::number(job.processId()),"/T","/F"});
#else
 if(job.processId()&&::kill(-pid_t(job.processId()),SIGTERM)!=0)job.terminate();
#endif
}
void MainWindow::closeEvent(QCloseEvent* e){try{if(openProgress){e->ignore();return;}if(job.state()!=QProcess::NotRunning){QMessageBox::information(this,uiText("任务未结束"),uiText("请先停止当前任务再关闭"));e->ignore();return;}if(maybeSave())e->accept();else e->ignore();}catch(const std::exception& ex){error(QString::fromUtf8(ex.what()));e->ignore();}}
