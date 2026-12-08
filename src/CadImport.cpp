#include "StudioLanguage.h"
#include "NativeRuntime.h"
#include "CadImport.h"
#include <QtWidgets>
#include <Standard_Failure.hxx>

CadImport::Result CadImport::read(const QString& path,int firstId,QWidget* parent){
 const QString worker=studioHelper("OpenMCGeometryWorker");
 if(!QFileInfo::exists(worker))throw std::runtime_error(uiText("缺少 OpenMCGeometryWorker，请重新安装软件"));
 QTemporaryDir temp;if(!temp.isValid())throw std::runtime_error(uiText("无法创建导入临时目录"));
 QString nonce=QUuid::createUuid().toString(QUuid::Id128);QFile input(temp.filePath("request.json"));
 if(!input.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法写入导入请求"));
 input.write(QJsonDocument(QJsonObject{{"path",QFileInfo(path).absoluteFilePath()},{"firstId",firstId},{"nonce",nonce}}).toJson());input.close();
 QDir logs(QDir::current().absoluteFilePath("logs"));if(!logs.mkpath(".")){logs=QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/logs");logs.mkpath(".");}
 QString logPath=logs.absoluteFilePath("cad-import-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+nonce.left(8)+".log");QFile log(logPath);log.open(QIODevice::WriteOnly);
 auto record=[&](const QByteArray& line){log.write(line);log.write("\n");log.flush();};record(QJsonDocument(QJsonObject{{"source",QFileInfo(path).absoluteFilePath()},{"worker",worker},{"nonce",nonce}}).toJson(QJsonDocument::Compact));
 QProgressDialog progress(uiText("正在启动 CAD 导入…"),uiText("取消"),0,0,parent);progress.setObjectName("cadImportProgress");progress.setWindowTitle(uiText("导入几何"));progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);progress.setAutoClose(false);progress.setAutoReset(false);progress.resize(570,140);
 QProcess process(parent);process.setObjectName("cadImportWorker");process.setWorkingDirectory(temp.path());
#ifdef Q_OS_WIN
 process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000;});
#endif
 QEventLoop loop;QTimer clock,deadline;QElapsedTimer elapsed;elapsed.start();QString stage=uiText("启动原生 CAD 工作进程");bool cancelled=false,timedOut=false;QByteArray pending;
 auto consume=[&]{auto bytes=process.readAllStandardOutput();if(bytes.isEmpty())return;record(bytes);pending+=bytes;while(pending.contains('\n')){auto end=pending.indexOf('\n');auto line=pending.left(end);pending.remove(0,end+1);auto event=QJsonDocument::fromJson(line).object();if(event["event"]!="progress")continue;stage=StudioLanguage::diagnosticText(event["stage"].toString());int percent=event["percent"].toInt(-1);progress.setRange(0,percent<0?0:100);if(percent>=0)progress.setValue(percent);progress.setLabelText(stage+QString(uiText("\n已用时 %1 秒")).arg(elapsed.elapsed()/1000));}};
 QObject::connect(&process,&QProcess::readyReadStandardOutput,&loop,consume);
 QObject::connect(&process,&QProcess::readyReadStandardError,&loop,[&]{record(process.readAllStandardError());});
 QObject::connect(&process,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),&loop,&QEventLoop::quit);
 QObject::connect(&process,&QProcess::errorOccurred,&loop,[&](QProcess::ProcessError error){if(error==QProcess::FailedToStart)loop.quit();});
 QObject::connect(&progress,&QProgressDialog::canceled,&loop,[&]{cancelled=true;process.kill();});
 deadline.setSingleShot(true);QObject::connect(&deadline,&QTimer::timeout,&loop,[&]{timedOut=true;process.kill();});
 QObject::connect(&clock,&QTimer::timeout,&loop,[&]{progress.setLabelText(stage+QString(uiText("\n已用时 %1 秒，可随时取消")).arg(elapsed.elapsed()/1000));});
 progress.show();process.start(worker,{input.fileName(),temp.filePath("result.json")});clock.start(250);deadline.start(15*60*1000);if(process.state()!=QProcess::NotRunning)loop.exec();deadline.stop();consume();record(process.readAllStandardError());
 record(QJsonDocument(QJsonObject{{"exitCode",process.exitCode()},{"exitStatus",int(process.exitStatus())},{"elapsedMs",elapsed.elapsed()},{"cancelled",cancelled},{"timedOut",timedOut}}).toJson(QJsonDocument::Compact));
 auto fail=[&](QString message)->void{record(message.toUtf8());throw std::runtime_error((message+uiText("\n当前几何未更改。日志：")+logPath).toStdString());};
 if(cancelled)fail(uiText("导入已取消"));if(timedOut)fail(uiText("导入超过 15 分钟，工作进程已停止"));if(process.error()==QProcess::FailedToStart)fail(uiText("CAD 工作进程未能启动：")+process.errorString());if(process.exitStatus()!=QProcess::NormalExit)fail(uiText("CAD 工作进程异常退出，已隔离故障"));
 QFile output(temp.filePath("result.json"));if(!output.open(QIODevice::ReadOnly))fail(uiText("CAD 工作进程没有返回结果"));QJsonParseError parse;auto result=QJsonDocument::fromJson(output.readAll(),&parse).object();if(parse.error!=QJsonParseError::NoError||result["protocol"]!=1||result["nonce"].toString()!=nonce)fail(uiText("CAD 返回结果无效"));
 if(process.exitCode()!=0||!result["ok"].toBool())fail(StudioLanguage::diagnosticText(result["error"].toString(uiText("CAD 导入失败"))));
 Result imported;imported.assembly=result["assembly"].toArray();imported.report=result["report"].toObject();imported.report["logFile"]=logPath;auto rows=result["bodies"].toArray();if(rows.isEmpty()||rows.size()!=imported.report["loadedParts"].toInt())fail(uiText("CAD 返回零件数量不一致"));
 stage=uiText("装载已检查的几何");progress.setRange(0,100);progress.setValue(96);int index=0;
 try{for(auto value:rows){auto row=value.toObject();if(row["bounds"].toArray().size()!=6||row["brep"].toString().isEmpty()||row["displayBrep"].toString().isEmpty())fail(uiText("CAD 返回的几何不完整"));CadBody body;body.shape=CadModel::fromBrep(row.take("displayBrep").toString());body.preparedMeshShape=body.shape;CadModel::primeDescription(body,row);row.remove("brep");body.data=row;imported.bodies.append(body);progress.setLabelText(QString(uiText("装载几何 %1 / %2")).arg(++index).arg(rows.size()));progress.setValue(96+index*3/rows.size());QCoreApplication::processEvents();if(cancelled)fail(uiText("导入已取消"));}}
 catch(const Standard_Failure& e){fail(QString::fromUtf8(e.GetMessageString()));}
 imported.report["elapsedMs"]=elapsed.elapsed();record(QJsonDocument(imported.report).toJson(QJsonDocument::Compact));clock.stop();QObject::disconnect(&progress,nullptr,&loop,nullptr);progress.close();return imported;
}
