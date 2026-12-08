#include "StudioLanguage.h"
#include "NativeRuntime.h"
#include "MainWindow.h"
#include "StudioAppearance.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
void saveJson(QString path,QJsonObject data){QSaveFile file(path);auto bytes=QJsonDocument(data).toJson();if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())throw std::runtime_error(uiText("无法保存转换检查文件"));}
QString stateText(QString state){return state=="passed"?uiText("试转通过"):state=="overlap"?uiText("已确认干涉"):state=="blocked"?uiText("Studio 检查拦截"):state=="failed"?uiText("转换失败"):state=="excluded"?uiText("不参与导出"):state=="running"?uiText("正在试转"):state=="unverified"?uiText("未验证"):uiText("待实际试转");}
QColor stateColor(QString state){return state=="passed"?QColor("#398b67"):state=="blocked"||state=="failed"||state=="overlap"?QColor("#bd5555"):state=="excluded"?QColor("#88929c"):QColor("#c09238");}
void fillItem(QTreeWidgetItem* item,const QJsonObject& body){
 item->setText(0,body["failureOrigin"]=="output_validation"?uiText("转换输出不完整"):stateText(body["state"].toString()));
 item->setIcon(0,StudioAppearance::icon("material",stateColor(body["state"].toString())));
 item->setText(1,body["cellId"].toVariant().toString());item->setText(2,body["label"].toString());
 const auto reason=StudioLanguage::diagnosticText(body["reason"].toString());
 item->setText(3,reason.simplified());item->setText(4,StudioLanguage::diagnosticText(body["advice"].toString()));
 for(int i=0;i<5;++i)item->setToolTip(i,i==3?reason:item->text(i));
 item->setData(0,Qt::UserRole,body["id"].toString());item->setData(0,Qt::UserRole+1,body);
}
}
void MainWindow::buildConversionPanel(){
 conversionPanel=new QWidget;conversionPanel->setObjectName("conversionCheckPanel");auto layout=new QVBoxLayout(conversionPanel);auto controls=new QHBoxLayout;
 conversionScope=new QComboBox;conversionScope->addItems({uiText("全部CAD几何"),uiText("仅选中几何")});conversionScope->setObjectName("conversionCheckScope");controls->addWidget(conversionScope);
 for(auto entry:QList<QPair<QString,bool>>{{uiText("CAD 快速预检"),false},{uiText("CAD 实际试转"),true}}){auto button=new QPushButton(entry.first);button->setObjectName(entry.second?"trialConversionButton":"preflightConversionButton");controls->addWidget(button);connect(button,&QPushButton::clicked,this,[this,entry]{protect([this,entry]{checkConversion(entry.second,conversionScope->currentIndex()==1);});});}
 auto locate=new QPushButton(uiText("定位选中问题"));locate->setObjectName("locateConversionProblem");controls->addWidget(locate);connect(locate,&QPushButton::clicked,this,[this]{if(auto item=conversionResults->currentItem())locateConversionBody(item->data(0,Qt::UserRole).toString());});auto preflight=new QPushButton(uiText("运行前检查"));preflight->setObjectName("runPreflightButton");controls->addWidget(preflight);
 connect(preflight,&QPushButton::clicked,this,[this]{protect([this]{runTask("preflight");});});controls->addStretch();layout->addLayout(controls);
 conversionSummary=new QLabel(uiText("按几何页的 CAD 导出方式检查。预检后可实际试转；双击结果可定位几何体。"));conversionSummary->setWordWrap(true);layout->addWidget(conversionSummary);
 conversionResults=new QTreeWidget;conversionResults->setObjectName("conversionCheckResults");conversionResults->setHeaderLabels({uiText("状态"),uiText("几何编号"),uiText("名称"),uiText("原因"),uiText("处理建议")});conversionResults->setRootIsDecorated(false);conversionResults->setUniformRowHeights(true);conversionResults->setWordWrap(false);for(int i=0;i<3;++i)conversionResults->header()->setSectionResizeMode(i,QHeaderView::ResizeToContents);conversionResults->setColumnWidth(3,340);conversionResults->header()->setStretchLastSection(true);layout->addWidget(conversionResults);infoTabs->addTab(conversionPanel,uiText("运行检查"));connect(conversionResults,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* item,int){locateConversionBody(item->data(0,Qt::UserRole).toString());});
 auto stale=[this]{if(conversionResults->topLevelItemCount()&&!conversionCheckRunning)conversionSummary->setText(uiText("几何或转换配置已改变：下方为上次结果，请重新检查。"));};connect(cad,&CadSession::modified,this,stale);connect(cad,&CadSession::materialsChanged,this,[stale](QStringList,int){stale();});
}
void MainWindow::locateConversionBody(const QString& id){
 if(id.isEmpty())return;
 tabs->setCurrentIndex(1);
 // Showing an object can rebuild the tree and restore the previous selection.
 // Select its current item after that refresh.
 cad->setVisible({id},true);
 bool found=false;
 {
  QSignalBlocker guard(geometryTree);
  QTreeWidgetItemIterator it(geometryTree);
  while(*it){
   auto item=*it;
   if(item->data(0,Qt::UserRole).toString()==id){
    for(auto parent=item->parent();parent;parent=parent->parent())parent->setExpanded(true);
    geometryTree->clearSelection();
    geometryTree->setCurrentItem(item,0,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    geometryTree->scrollToItem(item);found=true;break;
   }
   ++it;
  }
 }
 if(!found){statusBar()->showMessage(uiText("该几何已删除或结果已过期，请重新检查"));return;}
 geometrySelectionChanged();cad->call({{"command","view"},{"orientation","iso"},{"selectedOnly",true}});
}
void MainWindow::showConversionResults(const QJsonObject& report){
 conversionResults->clear();QMap<QString,int> counts;for(auto value:report["bodies"].toArray()){auto body=value.toObject();++counts[body["state"].toString()];fillItem(new QTreeWidgetItem(conversionResults),body);}
 if(report["scope"]=="assembly"){
  const int count=conversionResults->topLevelItemCount();
  QString hint=count?QString(uiText("已定位 %1 个相关栅元，双击可在几何树和视图中查看。")).arg(count):uiText("本次失败未提供可定位的栅元。");
  conversionSummary->setText(report["format"].toString()+" · "+hint);
  infoTabs->setCurrentWidget(conversionPanel);return;
 }
 conversionSummary->setText(QString(uiText("路线：%1 · 通过 %2 · 问题 %3 · 待试转/未验证 %4 · 不参与 %5\n%6")).arg(report["format"].toString()).arg(counts["passed"]).arg(counts["blocked"]+counts["failed"]+counts["overlap"]).arg(counts["pending"]+counts["unverified"]+counts["running"]).arg(counts["excluded"]).arg(report["state"]=="preflight"?uiText("预检不代表实际转换通过。可对全部或选中几何实际试转。"):uiText("逐体试转不替代整体干涉检查、材料配置和输运验证。")));infoTabs->setCurrentWidget(conversionPanel);
}
void MainWindow::showAssemblyConversionFailure(const QJsonObject& report){
 const QJsonObject check{{"scope","assembly"},{"state","failed"},{"format",report["format"]},
                         {"error",report["error"]},{"bodies",report["failedBodies"].toArray()}};
 sourceData["conversionCheckReport"]=check;
 showConversionResults(check);
 readinessReport->setPlainText(report["error"].toString());
 mark();
}
void MainWindow::clearPreviousAssemblyFailure(){
 if(sourceData.value("conversionCheckReport").toObject()["scope"]!="assembly")return;
 sourceData.remove("conversionCheckReport");conversionResults->clear();
 conversionSummary->setText(uiText("当前任务尚未报告转换失败的栅元。"));
 mark();
}
QJsonObject MainWindow::checkConversion(bool trial,bool selectedOnly){
 if(conversionCheckRunning||job.state()!=QProcess::NotRunning||cad->isEditing())throw std::runtime_error(uiText("请先结束当前任务或几何编辑"));if(choices["geometryMode"]->currentText()!="csg"||!cad->csgDisplayData().isEmpty())throw std::runtime_error(uiText("转换检查针对原生CAD实体；当前XML/H5M显示需先明确转为可编辑CAD"));
 QScopedValueRollback<bool> running(conversionCheckRunning,true);sync();auto ids=cad->selectedIds();QJsonArray rows;for(auto value:snapshot["bodies"].toArray())if(!selectedOnly||ids.contains(value.toObject()["id"].toString()))rows.append(value);if(rows.isEmpty())throw std::runtime_error(selectedOnly?uiText("请先选择要检查的几何体"):uiText("当前没有CAD几何"));
 QTemporaryDir temp;if(!temp.isValid())throw std::runtime_error(uiText("无法创建检查临时目录"));QString format=choices["cadExportFormat"]->currentText();QString runId=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+QUuid::createUuid().toString(QUuid::Id128).left(6);QString logDir=QDir::current().absoluteFilePath("logs/conversion-check-"+runId);QDir().mkpath(logDir);QFile logFile(logDir+"/check.log");logFile.open(QIODevice::WriteOnly);
 auto copyResource=[&](QString name){QFile file(":/scripts/"+name);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("缺少检查脚本"));QFile target(temp.filePath(name));if(!target.open(QIODevice::WriteOnly)||target.write(file.readAll())<0)throw std::runtime_error(uiText("无法写入检查脚本"));};
 QProgressDialog progress(uiText("准备转换检查…"),uiText("取消"),0,100,this);progress.setObjectName("conversionCheckProgress");progress.setWindowTitle(uiText("OpenMC 转换检查"));progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);progress.setAutoClose(false);progress.setAutoReset(false);progress.show();bool cancelled=false;
 auto execute=[&](QString executable,QString script,QString requestFile,QString resultFile,QProcessEnvironment env,int deadlineMs){
  QProcess process;process.setObjectName("conversionCheckWorker");process.setProcessEnvironment(env);process.setWorkingDirectory(temp.path());
#ifdef Q_OS_WIN
  process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000;});
  HANDLE processGroup=CreateJobObjectW(nullptr,nullptr);if(processGroup){JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;SetInformationJobObject(processGroup,JobObjectExtendedLimitInformation,&limits,sizeof(limits));}
  auto releaseGroup=qScopeGuard([&]{if(processGroup)CloseHandle(processGroup);});
  connect(&process,&QProcess::started,&process,[&]{if(!processGroup)return;HANDLE child=OpenProcess(PROCESS_SET_QUOTA|PROCESS_TERMINATE,FALSE,DWORD(process.processId()));if(child){if(!AssignProcessToJobObject(processGroup,child))logFile.write("Warning: process job assignment unavailable; cancellation uses process-tree fallback\n");CloseHandle(child);}});
#endif
  QEventLoop loop;QTimer timeout,killTimer;timeout.setSingleShot(true);killTimer.setSingleShot(true);QElapsedTimer elapsed;elapsed.start();QByteArray pending;bool timedOut=false;
  auto killTree=[&]{
#ifdef Q_OS_WIN
   if(process.state()!=QProcess::NotRunning&&process.processId()>0)QProcess::execute("taskkill",{"/PID",QString::number(process.processId()),"/T","/F"});
#endif
   process.kill();};
  auto stop=[&]{QFile flag(temp.filePath("cancel"));flag.open(QIODevice::WriteOnly);flag.write("cancel");flag.close();if(script.isEmpty())process.kill();else killTimer.start(3000);};
  auto consume=[&]{auto bytes=process.readAllStandardOutput();logFile.write(bytes);logFile.flush();pending+=bytes;while(pending.contains('\n')){auto end=pending.indexOf('\n');auto line=pending.left(end);pending.remove(0,end+1);auto event=QJsonDocument::fromJson(line).object();if(event["event"]=="progress"){progress.setLabelText(StudioLanguage::diagnosticText(event["stage"].toString()));progress.setValue(event["percent"].toInt());}else if(event["event"]=="body"){auto row=event["body"].toObject();progress.setLabelText(QString(uiText("实际试转 %1 / %2：%3")).arg(event["index"].toInt()).arg(event["total"].toInt()).arg(row["label"].toString()));progress.setValue(event["index"].toInt()*100/qMax(1,event["total"].toInt()));for(int i=0;i<conversionResults->topLevelItemCount();++i){auto item=conversionResults->topLevelItem(i);if(item->data(0,Qt::UserRole).toString()==row["id"].toString()){fillItem(item,row);break;}}}}};
  connect(&process,&QProcess::readyReadStandardOutput,&loop,consume);connect(&process,&QProcess::readyReadStandardError,&loop,[&]{logFile.write(process.readAllStandardError());logFile.flush();});connect(&process,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),&loop,&QEventLoop::quit);connect(&process,&QProcess::errorOccurred,&loop,[&](QProcess::ProcessError e){if(e==QProcess::FailedToStart)loop.quit();});connect(&progress,&QProgressDialog::canceled,&loop,[&]{cancelled=true;stop();});connect(&timeout,&QTimer::timeout,&loop,[&]{timedOut=true;stop();});connect(&killTimer,&QTimer::timeout,&loop,killTree);
  QStringList args;if(!script.isEmpty())args<<script;args<<requestFile<<resultFile;process.start(executable,args);timeout.start(deadlineMs);if(process.state()!=QProcess::NotRunning)loop.exec();timeout.stop();killTimer.stop();consume();logFile.write(process.readAllStandardError());logFile.write(QJsonDocument(QJsonObject{{"exitCode",process.exitCode()},{"exitStatus",int(process.exitStatus())},{"elapsedMs",elapsed.elapsed()},{"cancelled",cancelled},{"timedOut",timedOut}}).toJson());logFile.flush();
  QFile file(resultFile);QJsonObject result;if(file.open(QIODevice::ReadOnly))result=QJsonDocument::fromJson(file.readAll()).object();if(timedOut||process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0||result.isEmpty())return QJsonObject{{"state",cancelled?"cancelled":"failed"},{"error",timedOut?uiText("检查超时"):process.error()==QProcess::FailedToStart?uiText("检查程序无法启动：")+process.errorString():result["error"].toString(uiText("检查进程异常退出，未验证对象不能视为通过"))}};return result;
 };
 QJsonObject request{{"operation","conversion_preflight"},{"nonce",runId},{"bodies",rows},{"format",format},{"stage",temp.filePath("steps")},{"trial",trial}};auto input=temp.filePath("preflight.json"),output=temp.filePath("preflight-result.json");saveJson(input,request);
 auto result=execute(studioHelper("OpenMCGeometryWorker"),{},input,output,QProcessEnvironment::systemEnvironment(),30*60*1000);QJsonObject report=result["report"].toObject();
 if(!result["ok"].toBool()||cancelled){report={{"state",cancelled?"cancelled":"failed"},{"format",format}};QJsonArray failed;for(auto value:rows){auto row=value.toObject();row.remove("brep");row.remove("csg");row["state"]="unverified";row["reason"]=cancelled?uiText("检查已取消"):result["error"].toString(uiText("预检失败"));failed.append(row);}report["bodies"]=failed;}
 showConversionResults(report);
 if(trial&&!cancelled&&result["ok"].toBool()){
  bool eligible=false;for(auto row:report["bodies"].toArray())eligible|=row.toObject()["state"]=="pending";
  if(eligible){for(auto name:{"cad_check.py","cad_export.py","dagmc_adapter.py"})copyResource(name);auto python=format=="dagmc_h5m"?line("dagmcPython"):line("freecad");if(python.endsWith("pythonw.exe",Qt::CaseInsensitive))python.replace(python.size()-11,11,"python.exe");auto env=cadConverterEnvironment(python,format);
   QJsonObject trialRequest{{"report",report},{"format",format},{"stage",temp.path()},{"exportScript",temp.filePath("cad_export.py")},{"cancelFile",temp.filePath("cancel")},{"logDir",logDir},{"materials",materialPanel->items()},{"minMeshSize",line("dagmcMinSize").toDouble()},{"maxMeshSize",line("dagmcMaxSize").toDouble()},{"vendor",studioResourcePath("tools/cadpython")}};input=temp.filePath("trial.json");output=temp.filePath("trial-result.json");saveJson(input,trialRequest);progress.setValue(0);progress.show();
   result=execute(python,temp.filePath("cad_check.py"),input,output,env,24*60*60*1000);if(result.contains("bodies"))report=result;else{auto pending=report["bodies"].toArray();for(int i=0;i<pending.size();++i){auto row=pending[i].toObject();if(row["state"]=="pending"){row["state"]="unverified";row["reason"]=result["error"].toString(uiText("试转已取消"));row["advice"]=uiText("确认转换环境可用后重新检查");pending[i]=row;}}report["bodies"]=pending;report["state"]=result["state"];}
  }
 }
 progress.close();auto clean=report["bodies"].toArray();QStringList problems;for(int i=0;i<clean.size();++i){auto row=clean[i].toObject();row.remove("step");clean[i]=row;if(row["state"]=="blocked"||row["state"]=="failed")problems<<row["id"].toString();}report["bodies"]=clean;report["format"]=format;report["checkedAt"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODate);report["logDirectory"]=logDir;report["scope"]=selectedOnly?"selected-bodies":"all-bodies";report["geometryOnly"]=true;report["note"]=uiText("单体转换检查不代替整体干涉、材料和输运验证");saveJson(logDir+"/report.json",report);sourceData["conversionCheckReport"]=report;showConversionResults(report);if(!problems.isEmpty())cad->select(problems);appendLog(uiText("OpenMC转换检查报告：")+logDir+"/report.json");mark();return report;
}
