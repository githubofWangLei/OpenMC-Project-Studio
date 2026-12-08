#include "StudioLanguage.h"
#include "MainWindow.h"
#include "RunFiles.h"
#include "XmlImport.h"
#include <QtConcurrent/QtConcurrentRun>
#include <Standard_Failure.hxx>
#include <optional>

namespace {
using Progress = std::function<void(QString,int,int)>;

class OpenDialog final : public QDialog {
public:
 explicit OpenDialog(QWidget* parent) : QDialog(parent) {
  setObjectName("projectOpenDialog");
  setWindowFlag(Qt::WindowCloseButtonHint,false);
  setWindowModality(Qt::WindowModal);
 }
 void reject() override {}
protected:
 void closeEvent(QCloseEvent* event) override {event->ignore();}
};

QJsonObject readProject(const QString& path,const Progress& report,QString& materialNotice){
 QFile file(path);
 if(!file.open(QIODevice::ReadOnly))throw std::runtime_error(file.errorString().toStdString());
 QByteArray bytes;
 const qint64 total=file.size();
 if(total>0)bytes.reserve(total);
 while(!file.atEnd()){
  const auto chunk=file.read(4*1024*1024);
  if(chunk.isEmpty() && file.error()!=QFile::NoError)throw std::runtime_error(file.errorString().toStdString());
  bytes+=chunk;
  if(total>0)report(uiText("读取工程文件"),int(file.pos()*100/total),100);
 }
 report(uiText("解析工程文件"),0,0);
 QJsonParseError error;
 const auto document=QJsonDocument::fromJson(bytes,&error);
 if(error.error!=QJsonParseError::NoError)throw std::runtime_error(
  QString(uiText("工程 JSON 格式无效（字节 %1）  %2")).arg(error.offset).arg(error.errorString()).toStdString());
 auto o=document.object();
 if(o["schema"].toInt()!=1||o["application"]!="OpenMCStudio"||!o["materials"].isArray()||!o["bodies"].isArray())
  throw std::runtime_error(uiText("不是受支持的 .omcp 工程"));
 report(uiText("解析工程引用的 XML 和数据文件路径"),0,0);
 const auto directory=QFileInfo(path).absoluteDir();
 auto resolve=[&](const QString& name){
  return !name.isEmpty()&&!name.startsWith("/")&&QDir::isRelativePath(name)?directory.absoluteFilePath(name):name;
 };
 auto resolveKeys=[&](QJsonObject& object,const QStringList& keys){
  for(const auto& key:keys)if(object.contains(key))object[key]=resolve(object[key].toString());
 };
 auto resolveXml=[&](QJsonObject& object,const QString& key){
  if(object.contains(key))object[key]=XmlImport::resolveFiles(object[key].toString(),directory.absolutePath());
 };
 if(o["geometryMode"]=="xml"&&!o["geometryXml"].toString().isEmpty())o["bodies"]=QJsonArray{};
 // Older exports used the solver's DAGMC mode for both the solver and editor.
 const bool legacy=o["geometryMode"]=="dagmc"&&o["exported"].toBool()&&o["h5m"]=="geometry.h5m"&&
                   o.value("cadConversionReport").toObject()["format"]=="dagmc_h5m"&&!o["bodies"].toArray().isEmpty();
 const bool hasOverrides=!o.value("dagmcMaterialOverrides").toObject().isEmpty();
 if(legacy||(o["geometryMode"]=="csg"&&hasOverrides)){
  const auto error=restoreCadVolumeMaterials(o);
  if(error.isEmpty())o["geometryMode"]="csg";
  else if(hasOverrides)materialNotice=error;
 }
 resolveKeys(o,{"h5m"});
 if(o.value("cadConversionReport").toObject().contains("validatedSnapshot")){
  auto report=o["cadConversionReport"].toObject();auto binding=report["validatedSnapshot"].toObject();
  resolveKeys(binding,{"geometryFile"});report["validatedSnapshot"]=binding;o["cadConversionReport"]=report;
 }
 if(o["exported"].toBool())o["output"]=directory.absolutePath();
 if(o.contains("neutronics")){
  auto nuclear=o["neutronics"].toObject();
  resolveKeys(nuclear,{"chainFile"});
  auto variance=nuclear.value("variance").toObject();
  resolveKeys(variance,{"file","r2sNeutronFile","r2sPhotonFile"});
  for(const QString key:{"d1s","activation"}){
   if(!variance.value(key).isObject())continue;
   auto profile=variance[key].toObject();
   resolveKeys(profile,{"file"});variance[key]=profile;
  }
  if(variance.contains("r2sPhotonSteps")){
   auto steps=variance["r2sPhotonSteps"].toArray();
   for(int i=0;i<steps.size();++i){auto step=steps[i].toObject();resolveKeys(step,{"path"});steps[i]=step;}
   variance["r2sPhotonSteps"]=steps;
  }
  if(!variance.isEmpty())nuclear["variance"]=variance;
  o["neutronics"]=nuclear;
 }
 const auto display=o["csgDisplay"].toObject();
 if(display.contains("payloadFile")&&!QFileInfo::exists(display["payloadFile"].toString()))o.remove("csgDisplay");
 for(const auto* key:{"geometryXml","settingsXml","plotsXml"})resolveXml(o,key);
 if(o.contains("tallies")){
  auto tallies=o["tallies"].toArray();
  for(int i=0;i<tallies.size();++i){
   auto tally=tallies[i].toObject();resolveXml(tally,"xml");
   auto filters=tally.value("filters").toArray();
   for(int j=0;j<filters.size();++j){
    auto filter=filters[j].toObject();auto mesh=filter["mesh"].toObject();
    if(mesh.contains("filename")){
     resolveKeys(mesh,{"filename"});filter["mesh"]=mesh;filters[j]=filter;
    }
   }
   if(tally.contains("filters"))tally["filters"]=filters;
   tallies[i]=tally;
  }
  o["tallies"]=tallies;
 }
 auto sources=o["sources"].toArray();
 for(int i=0;i<sources.size();++i){
  auto source=sources[i].toObject();
  resolveXml(source,"xml");resolveKeys(source,{"filename","library"});sources[i]=source;
 }
 o["sources"]=sources;
 auto resolveOptions=[&](const QString& group,const QStringList& keys){
  auto options=o[group].toObject();resolveKeys(options,keys);
  if(!options.isEmpty())o[group]=options;
 };
 resolveOptions("sourceResultTools",{"bankPath","resultPath","candidateStatepoint","referenceStatepoint"});
 resolveOptions("solverTasks",{"chainFile","previousResults","mgLibrary"});
 if(!o.contains("worldAuto"))o["worldAuto"]="false";
 return o;
}
}

void MainWindow::open(const QString& path){
 if(openProgress)return;
 protect([this,path]{
  if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("请先结束当前任务再打开工程"));
  if(!maybeSave())return;
  OpenDialog dialog(this);
  dialog.setWindowTitle(uiText("打开工程 · ")+QFileInfo(path).fileName());
  auto layout=new QVBoxLayout(&dialog);
  auto label=new QLabel(&dialog);
  label->setObjectName("projectOpenStage");
  auto bar=new QProgressBar(&dialog);
  bar->setObjectName("projectOpenProgress");
  layout->addWidget(label);layout->addWidget(bar);
  dialog.setMinimumWidth(390);
  auto display=[&](const QString& stage,int done,int total){
   label->setText(stage);
   bar->setRange(0,total);
   if(total>0){
    bar->setFormat(stage==uiText("读取工程文件")?"%p%":"%v / %m");
    bar->setValue(done);
   }
  };
  display(uiText("读取工程文件"),0,0);
  dialog.show();
  QElapsedTimer paintClock;
  paintClock.start();
  openProgress=[&](QString stage,int done,int total){
   if(label->text()==stage && done!=total && paintClock.elapsed()<65)return;
   display(stage,done,total);
   paintClock.restart();
   QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  auto cleanup=qScopeGuard([&]{cad->setLoadProgress({});openProgress={};});
  QJsonObject project;
  QString materialNotice;
  std::optional<QVector<CadBody>> decoded;
  std::exception_ptr failure;
  QFutureWatcher<void> watcher;
  QEventLoop loop;
  connect(&watcher,&QFutureWatcher<void>::finished,&loop,&QEventLoop::quit);
  watcher.setFuture(QtConcurrent::run([&]{
   QString lastStage;
   QElapsedTimer publishClock;
   const Progress publish=[&](QString stage,int done,int total){
    if(lastStage==stage && done!=total && publishClock.elapsed()<65)return;
    lastStage=stage;publishClock.start();
    QMetaObject::invokeMethod(&dialog,[&,stage,done,total]{display(stage,done,total);},Qt::QueuedConnection);
   };
   try{
    project=readProject(path,publish,materialNotice);
    const auto rows=project["bodies"].toArray();
    const bool native=std::all_of(rows.begin(),rows.end(),[](const QJsonValue& v){
     const auto row=v.toObject();return row.contains("brep")||row.contains("csg");
    });
    if(native)decoded=CadSession::decodeProjectBodies(rows,publish);
   }catch(...){failure=std::current_exception();}
  }));
  loop.exec();
  watcher.waitForFinished();
  if(failure)std::rethrow_exception(failure);
  cad->setLoadProgress(openProgress);
  openProgress(uiText("恢复三维几何视图"),0,0);
  cad->setCompatibilityPython(project["freecad"].toString(line("freecad")));
  const auto scene=cad->loadDocument(project,decoded?&*decoded:nullptr);
  projectPath=path;projectFile->setText(path);
  activeDirectory.clear();filePreview->setCurrentIndex(0);
  openProgress(uiText("加载工程参数、材料、粒子源和 Tally"),0,0);
  apply(project,&scene);
  exportPath=line("output");exportedExpressions.clear();
  if(choices["geometryMode"]->currentText()=="xml"&&!sourceData["geometryXml"].toString().isEmpty()){
   openProgress(uiText("建立 CSG 栅元与曲面索引"),0,0);
   reconstruct();refreshInfo();
  }
  cad->call({{"command","fit"}});
  openProgress(uiText("加载运行记录"),0,0);
  refreshRunHistory(false);
  if(!materialNotice.isEmpty())appendLog(materialNotice);
  statusBar()->showMessage(materialNotice.isEmpty()?uiText("已打开工程 · ")+QFileInfo(path).fileName():materialNotice,5000);
 });
}
