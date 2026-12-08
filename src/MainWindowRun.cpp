#include "StudioLanguage.h"
#include "MainWindow.h"
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {
QJsonObject readState(const QDir& dir){
    QFile f(dir.filePath("engine-status.json"));
    return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject{};
}
void record(const QDir& dir,const QString& name,const QJsonObject& obj){
    QSaveFile f(dir.filePath(name));auto bytes=QJsonDocument(obj).toJson();
    if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())
        throw std::runtime_error((uiText("无法写入 ")+f.fileName()).toStdString());
}
}

void MainWindow::showTaskPhase(const QString& phase,int done,int total){
    const QString label=StudioLanguage::diagnosticText(phase);
    const QString count=total>0?QString("  %1 / %2").arg(done).arg(total):QString();
    const qint64 seconds=taskClock.isValid()?taskClock.elapsed()/1000:0;
    taskBanner->setText(label+count+QString(uiText("    已用 %1:%2")).arg(seconds/60).arg(seconds%60,2,10,QChar('0')));
    if(jobKind=="export"){
        exportProgress->show();exportProgress->setRange(0,total);
        if(total>0)exportProgress->setValue(done);
        exportProgress->setToolTip(label+count);
        if(exportReport->toPlainText().startsWith(uiText("正在导出")))
            exportReport->setPlainText(uiText("正在导出 · ")+label+count+"\n"+activeDirectory);
    }
    if(total>0){progress->setRange(0,100);progress->setValue(qBound(0,int(qint64(done)*100/total),100));progress->setFormat(label+"  %p%");}
    else{progress->setRange(0,0);progress->setFormat(label);}
}

void MainWindow::stageTask(const QString& task,const QString& folder,const QStringList& args,bool standalone){
    if(job.state()!=QProcess::NotRunning||preparingRun)throw std::runtime_error(uiText("请先结束当前任务"));
    if(!standalone&&cad->isEditing())throw std::runtime_error(uiText("请先应用或取消 CAD 编辑预览"));
    if(!standalone&&cadDirty&&choices["geometryMode"]->currentText()=="xml")
        throw std::runtime_error(uiText("CSG 预览发生修改，请先确认输运几何来源。"));
    QJsonObject cfg;
    if(standalone){cfg["materials"]=materialPanel->items();saveToolOptions(cfg);}
    else{
        if(choices["geometryMode"]->currentText()=="csg")clearPreviousAssemblyFailure();
        cfg=config();
        if(cadDirty&&choices["geometryMode"]->currentText()=="csg"){
            auto live=cad->snapshot();auto rows=live["bodies"].toArray();
            QHash<QString,QJsonObject> previous;
            for(auto v:cfg["bodies"].toArray())previous.insert(v.toObject()["id"].toString(),v.toObject());
            for(int i=0;i<rows.size();++i){auto r=rows[i].toObject();auto old=previous.value(r["id"].toString());
                if(!old.isEmpty()){r["material"]=old["material"];r["cellId"]=old["cellId"];}rows[i]=r;}
            cfg["bodies"]=rows;
        }
        for(auto v:cfg["bodies"].toArray())if(v.toObject().contains("materialUnresolved"))
            throw std::runtime_error(uiText("请先为未解析的 H5M 材料标签指定材料或空区"));
    }
    runEnvironment={{"backend",choices["backend"]->currentText()},{"distro",line("distro")},{"openmc",line("openmc")},{"python",line("python")},{"crossSections",line("crossSections")}};
    for(auto it=runEnvironment.begin();it!=runEnvironment.end();++it)cfg[it.key()]=it.value();
    QDir dir(folder);if(!dir.mkpath("."))throw std::runtime_error(uiText("无法创建运行目录"));
    record(dir,"run-manifest.json",{{"state","preparing"},{"runId",dir.dirName()},{"started",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},{"command",QJsonObject{{"task",task}}}});
    record(dir,"engine-status.json",{{"state","preparing"}});
    if(task=="export")record(dir,"export-report.json",{{"state","pending"}});
    activeDirectory=dir.absolutePath();pendingRunArgs=args;jobToken=QUuid::createUuid().toString();
    preparingRun=true;stopRequested=false;taskClock.start();previewReportSize=-1;
    QString notice=QString(uiText("已提交后台任务 · %1\n运行环境   %2  %3\n解释器   %4\n任务目录   %5"))
        .arg(task,runEnvironment["backend"].toString(),line("distro"),line("python"),activeDirectory);
    readinessReport->setPlainText(notice);infoTabs->setCurrentWidget(conversionPanel);appendLog(notice);
    if(task=="export"){
        exportReport->setPlainText(uiText("正在导出 · 准备工程快照\n")+activeDirectory);
        infoTabs->setCurrentWidget(exportReport);
    }else refreshRunHistory();
    showTaskPhase(uiText("正在准备工程"));monitor.start();statusBar()->showMessage(uiText("任务已提交，可继续查看工程"));
    QString exe=QCoreApplication::applicationDirPath()+"/OpenMCRunPreparation";
#ifdef Q_OS_WIN
    exe+=".exe";
#endif
    job.setProcessEnvironment(QProcessEnvironment::systemEnvironment());job.setWorkingDirectory(QDir::currentPath());
#ifdef Q_OS_UNIX
    job.setChildProcessModifier([]{::setsid();});
#endif
    job.start(exe,{activeDirectory});refreshJobActions();
    auto watcher=new QFutureWatcher<QByteArray>(this);
    connect(watcher,&QFutureWatcher<QByteArray>::finished,this,[this,watcher,token=jobToken]{
        if(preparingRun&&token==jobToken&&!stopRequested&&job.state()!=QProcess::NotRunning){
            job.write(watcher->result());job.closeWriteChannel();
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([cfg=std::move(cfg),standalone,task]{
        return QJsonDocument(QJsonObject{{"config",cfg},{"standalone",standalone},{"task",task}}).toJson(QJsonDocument::Compact);
    }));
}

void MainWindow::finishPreparation(int code,QProcess::ExitStatus end){
    preparingRun=false;
    QDir dir(activeDirectory);
    if(!stopRequested&&code==0&&end==QProcess::NormalExit){
        try{launch(pendingRunArgs,activeDirectory,runEnvironment);if(jobKind!="export")refreshRunHistory();return;}
        catch(const std::exception& e){appendLog(QString::fromUtf8(e.what()));}
    }
    auto state=readState(dir);
    QString reason=state["error"].toString(job.error()==QProcess::FailedToStart?job.errorString():QString(uiText("准备进程退出码 %1")).arg(code));
    if(stopRequested)reason=uiText("工程准备已取消");
    state["state"]=stopRequested?"stopped":"failed";state["error"]=reason;
    state["updated"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    try{record(dir,"engine-status.json",state);}
    catch(const std::exception& e){appendLog(QString::fromUtf8(e.what()));}
    if(!stopRequested&&state["cadFailure"].isObject())showAssemblyConversionFailure(state["cadFailure"].toObject());
    appendLog(reason);finishTask(code?code:1,end);
}
