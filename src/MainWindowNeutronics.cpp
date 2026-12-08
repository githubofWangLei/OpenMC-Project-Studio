#include "StudioLanguage.h"
#include "MainWindow.h"
#include "Paths.h"
namespace {
QJsonObject readObject(QString file){QFile f(file);if(!f.open(QIODevice::ReadOnly))return {};return QJsonDocument::fromJson(f.readAll()).object();}
void writeObject(QString file,QJsonObject value){QSaveFile f(file);if(!f.open(QIODevice::WriteOnly)||f.write(QJsonDocument(value).toJson())<0||!f.commit())throw std::runtime_error(uiText("无法写入工程快照"));}
QString runtimePath(QString path,bool wsl){return wsl?toWslPath(path):path;}
QString summarizeReadiness(QJsonObject report){
 auto cap=report["capabilities"].toObject();auto exe=cap["executable"].toObject();
 QStringList lines{report["state"]=="ready"?uiText("检查通过 (ready)"):uiText("存在阻止运行的问题 (blocked)"),
     "OpenMC "+cap["openmc"].toString(),uiText("核数据：")+report["nuclearData"].toString()};
 if(!exe.isEmpty())lines<<QString(uiText("所选内核   MPI %1   DAGMC %2")).arg(exe["mpi"].toBool()?uiText("可用"):uiText("未启用"),exe["dagmc"].toBool()?uiText("可用"):uiText("未启用"));
 auto issues=report["issues"].toArray();
 for(QString level:{"error","warning","info"})for(auto v:issues){auto i=v.toObject();if(i["level"]==level)lines<<QString("[%1] %2  %3").arg(level=="error"?uiText("错误"):level=="warning"?uiText("注意"):uiText("信息"),i["scope"].toString(),i["message"].toString());}
 auto changes=report["importedSettingsChanges"].toArray();
 if(!changes.isEmpty()){
  lines<<""<<uiText("相对导入 Settings 的变化（原值 → 运行值）");
  auto summary=[](QJsonArray a){QStringList values;for(auto v:a)values<<v.toString();auto text=values.join(" / ");return text.isEmpty()?QString(uiText("未指定")):text.size()>180?text.left(177)+"…":text;};
  for(auto v:changes){auto c=v.toObject();lines<<c["setting"].toString()+"   "+summary(c["imported"].toArray())+" → "+summary(c["effective"].toArray());}
 }
 return lines.join('\n');
}
}
void MainWindow::buildNeutronicsUi(QWidget* runPage){
 tabs->removeTab(tabs->indexOf(runPage));neutronics=new NeutronicsPanel;neutronics->prependRunPage(runPage);tabs->insertTab(tabs->indexOf(tallyPanel),neutronics,uiText("输运"));connect(neutronics,&NeutronicsPanel::changed,this,&MainWindow::mark);
 connect(neutronics,&NeutronicsPanel::responseRequested,this,[this](QJsonObject response){protect([this,response]()mutable{auto all=tallyPanel->items();int id=1;for(auto v:all)id=qMax(id,v.toObject()["id"].toInt()+1);response["id"]=id;tallyPanel->merge(QJsonArray{response});if(response["response"].toObject()["kind"]=="heating")choices["photonTransport"]->setCurrentText("true");mark();statusBar()->showMessage(uiText("中子学响应已加入当前工程Tally列表"));});});
 connect(neutronics,&NeutronicsPanel::taskRequested,this,[this](QString task){protect([this,task]{if(task=="results")readResults();else if(task=="history")showRunLog();else runTask(task);});});
 connect(neutronics,&NeutronicsPanel::selectionRequested,this,[this]{protect([this]{auto ids=cad->selectedIds();bool found=false;for(auto b:cad->scene())if(ids.contains(b.data["id"].toString())&&!b.data["preview"].toBool()){neutronics->addVolume(b.data["cellId"].toInt(),CadModel::describe(b)["volume_cm3"].toDouble());found=true;}if(!found)throw std::runtime_error(uiText("请选择完整的可编辑CAD实体；原始CSG请填写有效体积。"));});});
 readinessReport=new QPlainTextEdit;readinessReport->setObjectName("runtimeReadinessReport");readinessReport->setReadOnly(true);auto sections=new QSplitter(Qt::Horizontal);
 auto box=qobject_cast<QVBoxLayout*>(conversionPanel->layout());box->removeWidget(conversionResults);
 sections->addWidget(conversionResults);sections->addWidget(readinessReport);box->addWidget(sections,1);
 readinessReport->setPlaceholderText(uiText("运行环境、核数据、输入检查与任务状态"));

 recoveryTimer.setInterval(120000);connect(&recoveryTimer,&QTimer::timeout,this,[this]{if(openProgress||!dirty||job.state()!=QProcess::NotRunning||cad->isEditing()||cadDirty)return;try{auto folder=QDir::current().filePath("recovery");QDir().mkpath(folder);auto recovery=config();recovery["recoveryOriginalProject"]=projectPath;writeObject(QDir(folder).filePath(QString("session-%1.omcp").arg(QCoreApplication::applicationPid())),recovery);}catch(const std::exception& e){appendLog(uiText("自动恢复快照未写入：")+QString::fromUtf8(e.what()));}});recoveryTimer.start();
}
void MainWindow::locateCell(int id){QStringList selected;for(auto b:cad->scene())if(b.data["cellId"].toInt()==id)selected<<b.data["id"].toString();if(selected.isEmpty())selected<<"CSG_"+QString::number(id);cad->setVisible(selected,true);cad->select(selected);cad->call({{"command","view"},{"orientation","iso"},{"selectedOnly",true}});}
void MainWindow::runTask(QString task){
 if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("请先结束当前任务"));QString checkpoint;if(task=="restart"){checkpoint=QFileDialog::getOpenFileName(this,uiText("选择包含源库的Statepoint"),line("output"),"Statepoint (*.h5)");if(checkpoint.isEmpty())return;}
 auto base=line("output");if(base.isEmpty())base=QFileDialog::getExistingDirectory(this,uiText("选择工程运行根目录"));if(base.isEmpty())return;
 QString folder=QDir(base).filePath("runs/"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+QUuid::createUuid().toString(QUuid::Id128).left(6));
 const QStringList standalone{"source-capabilities","source-inspect","source-mesh-info","source-mesh-vtk","source-efficiency-info","source-efficiency","solver-inspect-mg","source-virtual","data-library","data-lost"};
 bool tool=task.startsWith("kernel-")||task.startsWith("solver-")||task.startsWith("source-")||task.startsWith("data-");
 QStringList args{"model.py"};QString engine=choices["engine"]->currentText();auto workflow=tool?QString():neutronics->value()["workflow"].toString();
 if(tool){args<<"--tool"<<task<<"--threads"<<line("threads");jobKind=task;}
 else if(task=="preflight"){args<<"--preflight"<<"--engine"<<engine;jobKind="preflight";}
 else if(task=="export"){jobKind="export";}
 else {args<<"--run"<<"--threads"<<line("threads");if(task=="geometry"){args<<"--debug";engine="subprocess";}args<<"--engine"<<engine;if(!checkpoint.isEmpty())args<<"--restart"<<runtimePath(checkpoint,choices["backend"]->currentText()=="WSL");jobKind=workflow!="transport"?"workflow":engine=="library"?"run-library":"run";}
 fields["output"]->setText(base);exportPath=base;stageTask(task,folder,args,standalone.contains(task));
}
void MainWindow::readResults(const QString& supplied){
 auto path=supplied;
 if(path.isEmpty())path=QFileDialog::getOpenFileName(this,uiText("打开计算结果"),lastResultFile.isEmpty()?line("output"):lastResultFile,ResultsPanel::fileFilter());
 if(path.isEmpty())return;
 if(!resultsPanel){
  resultsPanel=new ResultsPanel(this);resultsPanel->setWindowFlag(Qt::Window);
  resultsPanel->setAttribute(Qt::WA_DeleteOnClose);resultsPanel->resize(1050,700);
  connect(resultsPanel,&ResultsPanel::openRequested,this,[this]{readResults();});
  connect(resultsPanel,&ResultsPanel::openPathRequested,this,&MainWindow::readResults);
  connect(resultsPanel,&ResultsPanel::cellSelected,this,&MainWindow::locateCell);
 }
 lastResultFile=QFileInfo(path).absoluteFilePath();
 resultsPanel->setWindowTitle(uiText("OpenMC 计算结果 · ")+QFileInfo(path).fileName());
 resultsPanel->setRuntime(choices["backend"]->currentText()=="WSL",line("distro"),line("python"));
 resultsPanel->openFile(path);
 if(resultsPanel->isMinimized())resultsPanel->showNormal();else resultsPanel->show();
 resultsPanel->raise();resultsPanel->activateWindow();
}
void MainWindow::finishTask(int code,QProcess::ExitStatus exitStatus){
 monitor.stop();inspectOutput();auto state=readObject(QDir(activeDirectory).filePath("engine-status.json"));QString outcome=stopRequested||state["state"]=="stopped"?"stopped":code||exitStatus!=QProcess::NormalExit?"failed":state["state"].toString();if(outcome=="starting"||outcome.isEmpty())outcome=code==0?"finished":"failed";
 if(jobKind=="export"){
  if(outcome!="stopped"&&outcome!="failed"&&(outcome!="exported"||
     readObject(QDir(activeDirectory).filePath("export-report.json"))["state"]!="exported")){
   outcome="failed";state["error"]=uiText("未收到本次 XML 导出完成报告");
  }
  exportProgress->hide();exportLock.reset();
  if(outcome=="failed"||outcome=="stopped")exportReport->setPlainText((outcome=="failed"?QString(uiText("导出失败")):QString(uiText("导出已停止")))+"\n"+state["error"].toString().trimmed().section('\n',-1).left(480)+"\n"+activeDirectory);
 }
 QString label=outcome=="stopped"?uiText("用户已停止；已完成的批次与产物已保留"):outcome=="failed"?uiText("任务失败，请查看运行检查和日志"):outcome=="checked"?uiText("运行前检查完成"):outcome=="exported"?uiText("工程生成完成"):uiText("任务正常完成");statusBar()->showMessage(label);appendLog(label);progress->setFormat("%p%");progress->setRange(0,100);if(outcome=="finished"||outcome=="exported"||outcome=="checked")progress->setValue(100);
 auto manifest=readObject(QDir(activeDirectory).filePath("run-manifest.json"));if(!manifest.isEmpty()&&(outcome=="stopped"||outcome=="failed")){manifest["state"]=outcome;manifest["ended"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODate);writeObject(QDir(activeDirectory).filePath("run-manifest.json"),manifest);}
 auto readiness=readObject(QDir(activeDirectory).filePath("preflight-report.json"));if(!readiness.isEmpty()){readinessReport->setPlainText(summarizeReadiness(readiness));if(jobKind=="preflight"||outcome=="failed")infoTabs->setCurrentWidget(conversionPanel);}
 if(outcome=="failed"||outcome=="stopped"){
  QString reason=state["error"].toString();
  if(reason.isEmpty())reason=job.error()==QProcess::FailedToStart?job.errorString():QString(uiText("退出码 %1")).arg(code);
  readinessReport->appendPlainText(label+"\n"+reason+uiText("\n任务目录   ")+activeDirectory);
  infoTabs->setCurrentWidget(conversionPanel);
 }
 taskBanner->setText(label);
 auto ww=state["weightWindows"].toObject();
 if(ww.isEmpty()&&!preparingRun&&jobKind!="export")ww=readObject(QDir(activeDirectory).filePath("weight-window-report.json"));
 if(!ww.isEmpty()&&QFileInfo::exists(QDir(activeDirectory).filePath(ww["path"].toString()))){
 QString message=uiText("权窗已生成   ")+QDir(activeDirectory).filePath(ww["path"].toString());
  appendLog(message);readinessReport->appendPlainText(message);
 }
 if(outcome=="finished"){
  QDir run(activeDirectory);
  const auto windowFile=run.absoluteFilePath("r2s-weight-window-report.json");
  if(QFileInfo(windowFile).isFile()){
   const auto stages=readObject(windowFile)["stages"].toArray();
   QStringList lines;bool hasFiles=false;
   for(auto v:stages){
    const auto stage=v.toObject();
    QString label=stage["particle"]=="neutron"?uiText("辐照中子"):QString(uiText("衰变光子 · 第 %1 步 (%2 s)")).arg(stage["timeIndex"].toInt()).arg(stage["timeSeconds"].toDouble(),0,'g',12);
    if(stage["state"]=="zero_decay_photon_source"){lines<<label+uiText(" · 源强为零，已跳过");continue;}
    hasFiles=true;lines<<label+QString(uiText(" · 有效网格能群 %1/%2 · ")).arg(stage["positiveBins"].toInt()).arg(stage["totalBins"].toInt())+run.absoluteFilePath(stage["path"].toString());
   }
   if(hasFiles){neutronics->setGeneratedWindowReport(windowFile);lines<<uiText("可在“输运 → 减方差”点击“应用本次生成的权窗”。");}
   if(!lines.isEmpty()){appendLog(lines.join('\n'));readinessReport->appendPlainText(lines.join('\n'));}
  }
  for(const auto name:{"d1s-responses.csv","workflow-results.json","activation-results.json","results/results.json"}){
   auto file=run.absoluteFilePath(name);
   if(QFileInfo(file).isFile()){lastResultFile=file;appendLog(uiText("计算结果：")+file);break;}
  }
 }
 if(outcome=="finished")showToolResults(jobKind,activeDirectory);
 refreshRunHistory();refreshJobActions();
}
