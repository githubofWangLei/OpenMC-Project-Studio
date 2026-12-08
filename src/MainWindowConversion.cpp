#include "StudioLanguage.h"
#include "CadRunExport.h"
#include "MainWindow.h"
#include <STEPControl_Writer.hxx>
#include <STEPControl_StepModelType.hxx>
#include <Standard_Failure.hxx>
#include <sstream>
namespace {
void write(QString path,QByteArray data){QSaveFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(data)!=data.size()||!f.commit())throw std::runtime_error((uiText("无法写入 ")+path).toStdString());}
}
void MainWindow::exportCadGeometry(const QString& selection)try{
 if(job.state()!=QProcess::NotRunning)throw std::runtime_error(uiText("请等待当前任务完成"));if(cad->isEditing())throw std::runtime_error(uiText("请先应用或取消直接编辑预览，再导出几何。"));
 if(choices["geometryMode"]->currentText()!="csg")throw std::runtime_error(uiText("CAD 格式转换需要可编辑实体。请先导入 CAD，或将已有几何导入为可编辑实体。"));
 QString folder=selection;if(folder.isEmpty())folder=QFileDialog::getExistingDirectory(this,uiText("选择CAD几何导出目录"));if(folder.isEmpty())return;
 clearPreviousAssemblyFailure();
 sync();auto interference=checkInterference(true,true);auto format=choices["cadExportFormat"]->currentText();QTemporaryDir temporary;QDir stage(temporary.path());stage.mkdir("result");QJsonArray rows,profiles;
 for(const auto& body:cad->scene()){
  auto row=CadModel::describe(body,false);
  if(row["role"]=="profile"){profiles.append(row["label"]);appendLog(uiText("构造轮廓不参与输运导出：")+row["label"].toString());continue;}
  auto path=stage.filePath(QString("body_%1.step").arg(rows.size()+1));
  writeCadBodyStep(body.shape,path,row,format);
  row["step"]=path;row.remove("brep");row.remove("csg");rows.append(row);
 }
 if(rows.isEmpty())throw std::runtime_error(uiText("没有可导出的CAD实体"));
 bool validMin,validMax;double minimum=line("dagmcMinSize").toDouble(&validMin),maximum=line("dagmcMaxSize").toDouble(&validMax);if(format=="dagmc_h5m"&&(!validMin||!validMax||minimum<=0||maximum<minimum))throw std::runtime_error(uiText("H5M网格尺寸需要0 < 最小值 ≤ 最大值，单位cm"));
 QJsonObject request{{"format",format},{"output",stage.filePath("result")},{"bodies",rows},{"materials",materialPanel->items()},{"minMeshSize",minimum},{"maxMeshSize",maximum},{"vendor",studioResourcePath("tools/cadpython")}};
 QFile adapter(":/scripts/dagmc_adapter.py");if(!adapter.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("缺少DAGMC适配器"));write(stage.filePath("dagmc_adapter.py"),adapter.readAll());QFile resource(":/scripts/cad_export.py");if(!resource.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("缺少转换脚本"));write(stage.filePath("cad_export.py"),resource.readAll());write(stage.filePath("request.json"),QJsonDocument(request).toJson());QString python=format=="dagmc_h5m"?line("dagmcPython"):line("freecad");if(python.endsWith("pythonw.exe",Qt::CaseInsensitive))python.replace(python.size()-11,11,"python.exe");if(!QFileInfo::exists(python))throw std::runtime_error(uiText("请在环境页设置对应转换器的本机Python路径"));
 QProcess process;process.setProcessEnvironment(cadConverterEnvironment(python,format));process.setWorkingDirectory(stage.path());
 QProgressDialog progress(format=="dagmc_h5m"?uiText("cad_to_dagmc：正在生成H5M…"):uiText("GEOUNED：正在转换CAD…"),uiText("取消"),0,0,this);progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);QEventLoop loop;QByteArray stdoutBuffer,stderrBuffer;QTimer timeout;timeout.setSingleShot(true);connect(&process,&QProcess::readyReadStandardOutput,this,[&]{appendProcessOutput(stdoutBuffer,process.readAllStandardOutput());});connect(&process,&QProcess::readyReadStandardError,this,[&]{appendProcessOutput(stderrBuffer,process.readAllStandardError());});connect(&process,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),&loop,&QEventLoop::quit);connect(&process,&QProcess::errorOccurred,&loop,&QEventLoop::quit);bool cancelled=false,timedOut=false;connect(&progress,&QProgressDialog::canceled,&loop,[&]{cancelled=true;process.kill();});connect(&timeout,&QTimer::timeout,&loop,[&]{timedOut=true;process.kill();});process.start(python,{stage.filePath("cad_export.py"),stage.filePath("request.json"),stage.filePath("result/conversion-report.json")});timeout.start(30*60*1000);if(process.state()!=QProcess::NotRunning)loop.exec();appendProcessOutput(stdoutBuffer,process.readAllStandardOutput(),true);appendProcessOutput(stderrBuffer,process.readAllStandardError(),true);timeout.stop();QObject::disconnect(&progress,nullptr,&loop,nullptr);progress.close();if(cancelled||timedOut)throw std::runtime_error(cancelled?uiText("转换已取消；现有工程几何未改变"):uiText("转换超时"));
 QFile reportFile(stage.filePath("result/conversion-report.json"));QJsonObject report;
 if(reportFile.open(QIODevice::ReadOnly)){report=QJsonDocument::fromJson(reportFile.readAll()).object();reportFile.close();}
 report["constructionProfiles"]=profiles;report["interferenceCheck"]=interference;
 if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0||report["state"]!="exported"){
  report["format"]=format;report["error"]=uiText("转换失败：")+report["error"].toString(uiText("转换器未生成有效报告。")+process.errorString());
  throw CadConversionFailure(report);
 }
 write(stage.filePath("result/conversion-report.json"),QJsonDocument(report).toJson(QJsonDocument::Indented));QDir().mkpath(folder);QDirIterator it(stage.filePath("result"),QDir::Files,QDirIterator::Subdirectories);while(it.hasNext()){auto source=it.next();auto relative=QDir(stage.filePath("result")).relativeFilePath(source);auto target=QDir(folder).filePath(relative);QDir().mkpath(QFileInfo(target).absolutePath());QFile f(source);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("无法读取转换结果"));write(target,f.readAll());}
 if(format!="dagmc_h5m"){cad->call({{"command","cache_conversion"},{"bodies",report["bodies"]}});sync();}sourceData["cadConversionReport"]=report;
 QStringList summary{QString(uiText("CAD 几何已导出为 %1")).arg(format),QString(uiText("参与转换的实体 %1 个")).arg(rows.size()),uiText("输出目录  ")+QDir(folder).absolutePath()};
 for(const auto warning:report["warnings"].toArray())summary<<warning.toString();
 exportReport->setPlainText(summary.join('\n'));infoTabs->setCurrentWidget(exportReport);appendLog(uiText("CAD导出完成：")+QDir(folder).absolutePath()+" / "+format);statusBar()->showMessage(uiText("CAD几何导出完成"));
}catch(const CadConversionFailure& error){
 const auto count=error.report["failedBodies"].toArray().size();
 const auto reason=error.report["error"].toString().simplified().left(360);
 QStringList lines{uiText("CAD 导出失败"),reason};
 if(count)lines<<QString(uiText("已在运行检查中列出 %1 个相关栅元。")).arg(count);
 exportReport->setPlainText(lines.join('\n'));
 showAssemblyConversionFailure(error.report);throw;
}catch(const std::exception& error){
 exportReport->setPlainText(uiText("CAD 导出未完成\n")+QString::fromUtf8(error.what()).simplified().left(360));
 throw;
}

QJsonObject MainWindow::checkInterference(bool enforce,bool cadOnly){
 QJsonObject report;
 bool unavailable=false;
 if(!cadOnly&&choices["geometryMode"]->currentText()!="csg"){
  unavailable=true;report={{"passed",false},{"issues",QJsonArray{QJsonObject{{"reason",uiText("原始 XML/H5M 模型需使用输运几何检查")}}}}};
 }else{
  QApplication::setOverrideCursor(Qt::WaitCursor);auto restore=qScopeGuard([]{QApplication::restoreOverrideCursor();});
  report=CadModel::interference(cad->scene());
  for(const auto& body:cad->scene())if(body.data["preview"].toBool()){
   unavailable=true;report["passed"]=false;auto issues=report["issues"].toArray();
   issues.append(QJsonObject{{"reason",uiText("有界显示预览缺少完整输运几何")}});report["issues"]=issues;break;
  }
 }
 const bool overlap=!report["overlaps"].toArray().isEmpty();
 if(unavailable)report["state"]="unavailable";
 const QString summary=unavailable?uiText("缺少完整 CAD 输入"):overlap?uiText("已确认干涉，禁止导出：")+CadModel::overlapDescription(report["overlaps"].toArray().first().toObject()):report["passed"].toBool()?uiText("通过"):uiText("检查存在提示，继续交由转换器处理");
 exportReport->setPlainText(QString(uiText("几何干涉检查：%1\n干涉 %2 对，检查提示 %3 项。")).arg(summary).arg(report["overlaps"].toArray().size()).arg(report["issues"].toArray().size()));infoTabs->setCurrentWidget(exportReport);appendLog(uiText("几何干涉检查：")+summary);
 QStringList ids;for(auto v:report["overlaps"].toArray()){auto p=v.toObject();ids<<p["first"].toString()<<p["second"].toString();}ids.removeDuplicates();if(!ids.isEmpty())cad->select(ids);
 if(enforce&&(overlap||unavailable)){
  auto failures=CadModel::overlapBodies(report);
  if(unavailable)for(const auto& body:cad->scene())if(body.data["preview"].toBool())failures.append(cadFailedBody(body.data,uiText("有界显示预览缺少完整输运几何")));
  throw CadConversionFailure({{"format",uiText("CAD 干涉检查")},{"error",summary},{"failedBodies",failures}});
 }
 return report;
}
