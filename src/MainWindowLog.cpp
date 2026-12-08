#include "StudioLanguage.h"
#include "MainWindow.h"

namespace {
QJsonObject readRecord(const QString& filename){
 QFile file(filename);
 if(!file.open(QIODevice::ReadOnly))return {};
 return QJsonDocument::fromJson(file.readAll()).object();
}

QString logFile(const QDir& folder){
 for(const auto* name:{"session.log","transport.log"}){
  const auto path=folder.filePath(name);
  if(QFileInfo(path).isFile())return path;
 }
 return {};
}
QString historySettingsGroup(const QDir& runs){
 auto path=QFileInfo(runs.absolutePath()).canonicalFilePath();
 if(path.isEmpty())path=runs.absolutePath();
#ifdef Q_OS_WIN
 path=path.toCaseFolded();
#endif
 return "runHistory/hidden/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex());
}
QString historyEntryKey(const QString& name){
 return QString::fromLatin1(QCryptographicHash::hash(name.toUtf8(),QCryptographicHash::Sha256).toHex());
}
QString stateLabel(const QString& state){
 static const QHash<QString,QString> names{
  {"preparing",uiText("准备中")},{"starting",uiText("启动中")},{"running",uiText("运行中")},{"finished",uiText("已完成")},
  {"failed",uiText("失败")},{"stopped",uiText("已停止")},{"checked",uiText("已检查")},{"exported",uiText("已导出")}
 };
 return names.value(state,state);
}
}

void MainWindow::appendLog(const QString& message){
 const QString timestamp=QDateTime::currentDateTime().toString("[yyyy-MM-dd HH:mm:ss] ");
 QStringList rendered;
 for(const auto& line:message.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts)){
  if(!line.trimmed().isEmpty())rendered<<timestamp+line;
 }
 if(!rendered.isEmpty())log->appendPlainText(rendered.join('\n'));
}

void MainWindow::appendProcessOutput(QByteArray& buffer,const QByteArray& bytes,bool flush){
 buffer+=bytes;
 const qsizetype end=qMax(buffer.lastIndexOf('\n'),buffer.lastIndexOf('\r'));
 const qsizetype count=flush?buffer.size():end+1;
 if(count==0)return;
 appendLog(QString::fromUtf8(buffer.constData(),count));
 buffer.remove(0,count);
}

void MainWindow::buildRunLog(){
 auto split=new QSplitter(Qt::Horizontal);
 runLogPage=split;
 split->setObjectName("runLogPage");
 runHistory=new QTreeWidget;
 runHistory->setObjectName("runHistory");
 runHistory->setRootIsDecorated(false);
 runHistory->setHeaderLabels({uiText("任务记录"),uiText("状态"),"OpenMC",uiText("输入摘要")});
 runHistory->setToolTip(uiText("单击查看日志，双击打开该次运行的结果或目录"));
 runHistory->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
 split->addWidget(runHistory);
 logViews=new QStackedWidget;
 log=new QPlainTextEdit;
 log->setObjectName("runtimeLog");log->setReadOnly(true);log->setMaximumBlockCount(15000);
 log->setPlaceholderText(uiText("当前会话的运行消息将显示在这里"));
 archivedLog=new QPlainTextEdit;
 archivedLog->setReadOnly(true);archivedLog->setObjectName("archivedRunLog");
 logViews->addWidget(log);logViews->addWidget(archivedLog);
 auto clear=new QAction(uiText("清除日志"),split);
 clear->setObjectName("clearRunLog");
 for(auto edit:{log,archivedLog}){
  edit->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(edit,&QWidget::customContextMenuRequested,this,[edit,clear](QPoint point){
   std::unique_ptr<QMenu> menu(edit->createStandardContextMenu(point));
   menu->addSeparator();menu->addAction(clear);
   menu->exec(edit->viewport()->mapToGlobal(point));
  });
 }
 connect(clear,&QAction::triggered,this,[this]{
  if(logViews->currentWidget()==log){log->clear();return;}
  const QString folder=archivedLog->property("shownFolder").toString();
  clearedLogOffsets.insert(folder,archivedLog->property("shownBytes").toLongLong());
  displayRunLog();
 });
 split->addWidget(logViews);split->setSizes({310,700});split->setStretchFactor(1,1);
 infoTabs->addTab(split,uiText("运行日志"));
 connect(runHistory,&QTreeWidget::currentItemChanged,this,[this]{displayRunLog();});
 connect(runHistory,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* item,int){
  const auto folder=item->data(0,Qt::UserRole).toString();
  if(!folder.isEmpty())protect([&]{openRunResults(folder);});
 });
 runHistory->setContextMenuPolicy(Qt::CustomContextMenu);
 connect(runHistory,&QWidget::customContextMenuRequested,this,[this](QPoint point){
  auto item=runHistory->itemAt(point);
  const QString folder=item?item->data(0,Qt::UserRole).toString():QString();
  QMenu menu;
  if(!folder.isEmpty()){
   const auto path=logFile(QDir(folder));
   menu.addAction(uiText("打开完整日志"),this,[path]{QDesktopServices::openUrl(QUrl::fromLocalFile(path));})->setEnabled(!path.isEmpty());
   menu.addAction(uiText("打开结果"),this,[this,folder]{protect([&]{openRunResults(folder);});});
   menu.addAction(uiText("打开任务目录"),this,[folder]{QDesktopServices::openUrl(QUrl::fromLocalFile(folder));});
   menu.addSeparator();
  }
  auto hide=[this](const QStringList& folders){
   QSettings preferences("OpenMCStudio","OpenMCStudio");
   for(const auto& path:folders){
    const QFileInfo info(path);
    preferences.setValue(historySettingsGroup(info.absoluteDir())+"/"+historyEntryKey(info.fileName()),true);
   }
   preferences.sync();refreshRunHistory();
  };
  if(!folder.isEmpty())menu.addAction(uiText("清除此任务记录"),this,[hide,folder]{hide({folder});});
  auto all=menu.addAction(uiText("清除任务列表"),this,[this,hide]{
   QStringList folders;
   for(int i=0;i<runHistory->topLevelItemCount();++i){
    auto folder=runHistory->topLevelItem(i)->data(0,Qt::UserRole).toString();
    if(!folder.isEmpty())folders<<folder;
   }
   hide(folders);
  });
  all->setEnabled(runHistory->topLevelItemCount()>1);
  menu.exec(runHistory->viewport()->mapToGlobal(point));
 });
 connect(infoTabs,&QTabWidget::currentChanged,this,[this]{if(infoTabs->currentWidget()==runLogPage)refreshRunHistory();});
 auto timer=new QTimer(split);timer->setInterval(1000);
 connect(timer,&QTimer::timeout,this,[this]{
  if(!archivedLog->isVisible()||job.state()==QProcess::NotRunning||!runHistory->currentItem())return;
  if(runHistory->currentItem()->data(0,Qt::UserRole).toString()!=activeDirectory)return;
  const QFileInfo file(logFile(QDir(activeDirectory)));
  if(file.size()!=archivedLog->property("shownBytes").toLongLong())displayRunLog();
 });
 timer->start();
}

void MainWindow::showRunLog(){
 if(infoTabs->currentWidget()==runLogPage)refreshRunHistory();
 else infoTabs->setCurrentWidget(runLogPage);
}

void MainWindow::refreshRunHistory(bool preserveSelection){
 if(!runHistory)return;
 const auto current=runHistory->currentItem();
 const QString selected=preserveSelection&&current?current->data(0,Qt::UserRole).toString():QString();
 {
  QSignalBlocker guard(runHistory);
  runHistory->clear();
  auto target=new QTreeWidgetItem(runHistory,{uiText("当前会话")});
  auto output=line("output");
  if(!output.isEmpty()){
   QDir runs(QDir(output).filePath("runs"));
   const auto entries=runs.entryList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name|QDir::Reversed);
   QSettings preferences("OpenMCStudio","OpenMCStudio");preferences.beginGroup(historySettingsGroup(runs));
   int scanned=0;
   for(const auto& name:entries){
    if(openProgress)openProgress(uiText("读取运行记录"),++scanned,entries.size());
    if(preferences.contains(historyEntryKey(name)))continue;
    const auto folder=runs.absoluteFilePath(name);
    const auto record=readRecord(QDir(folder).filePath("run-manifest.json"));
    auto item=new QTreeWidgetItem(runHistory,{name,stateLabel(record["state"].toString("preparing")),
                                             record["openmc"].toString(),record["inputDigest"].toString().left(12)});
    item->setData(0,Qt::UserRole,folder);item->setToolTip(0,folder);
    if(folder==selected)target=item;
   }
  }
  runHistory->setCurrentItem(target);
 }
 displayRunLog();
}

void MainWindow::displayRunLog(){
 const auto current=runHistory->currentItem();
 const auto path=current?current->data(0,Qt::UserRole).toString():QString();
 if(path.isEmpty()){logViews->setCurrentWidget(log);return;}
 logViews->setCurrentWidget(archivedLog);
 const QDir folder(path);
 QStringList lines{current->text(0)+"  ·  "+current->text(1),path};
 // A preparation failure can predate the creation of session.log.
 if(path!=activeDirectory||job.state()==QProcess::NotRunning){
  const auto state=readRecord(folder.filePath("engine-status.json"));
  const auto reason=state["error"].toString();
  const auto updated=QDateTime::fromString(state["updated"].toString(),Qt::ISODate);
  const auto stamp=updated.isValid()?updated.toLocalTime().toString("[yyyy-MM-dd HH:mm:ss] "):QString();
  for(const auto& entry:reason.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts))
    if(!entry.trimmed().isEmpty())lines<<stamp+entry;
 }
 QFile file(logFile(folder));
 constexpr qint64 limit=512*1024;
 archivedLog->setProperty("shownBytes",0);
 const bool cleared=clearedLogOffsets.contains(path);
 if(cleared)lines.clear();
 if(!file.fileName().isEmpty()&&file.open(QIODevice::ReadOnly)){
  auto size=file.size();
  archivedLog->setProperty("shownBytes",size);
  auto offset=clearedLogOffsets.value(path);
  if(offset>size){offset=0;clearedLogOffsets.remove(path);}
  file.seek(qMax(offset,size-limit));
  if(size-offset>limit){
   lines<<uiText("仅显示末尾 512 KiB。右键任务记录可打开完整日志。");
  }
  for(const auto& entry:QString::fromUtf8(file.read(limit)).split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts))
   if(!entry.trimmed().isEmpty())lines<<entry;
 }else if(!cleared)lines<<uiText("此任务尚无文本日志。");
 const bool same=archivedLog->property("shownFolder").toString()==path;
 auto scroll=archivedLog->verticalScrollBar();
 int position=scroll->value();bool follow=!same||position==scroll->maximum();
 archivedLog->setPlainText(lines.join('\n'));
 scroll->setValue(follow?scroll->maximum():position);
 archivedLog->setProperty("shownFolder",path);
}

void MainWindow::openRunResults(const QString& path){
 const QDir folder(path);
 if(QFileInfo(folder.filePath("d1s-responses.csv")).isFile()){readResults(folder.filePath("d1s-responses.csv"));return;}
 const auto manifest=readRecord(folder.filePath("run-manifest.json"));
 auto task=manifest["command"].toObject()["tool"].toString();
 if(!task.isEmpty()&&manifest["state"]=="finished"){showToolResults(task,path);return;}
 if(QFileInfo::exists(folder.filePath("activation-results.json"))){readResults(folder.filePath("activation-results.json"));return;}
 auto files=folder.entryList({"statepoint*.h5"},QDir::Files,QDir::Time);
 if(!files.isEmpty())readResults(folder.filePath(files.first()));
 else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
