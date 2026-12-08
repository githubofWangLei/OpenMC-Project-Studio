#include "StudioLanguage.h"
#include "ResultsPanel.h"
#include "ResultPlot.h"
#include "MeshExplorer.h"
#include "RawResultsView.h"
#include <QtEndian>
#include "Paths.h"
#include <algorithm>

namespace {
QString number(QJsonValue v) {
    return v.isDouble() ? QString::number(v.toDouble(),'g',7) : QStringLiteral("—");
}
QJsonObject readJson(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject{};
}
QString displayGroup(const QJsonObject& field) {
    QString group=field["group"].toString();
    if (group.isEmpty()) group=uiText("全部");
    return group+"   ["+field["unit"].toString()+"]";
}
QVector<double> numbers(QJsonArray a) {
    QVector<double> values;
    values.reserve(a.size());
    for (const auto& v:a) values.append(v.toDouble());
    return values;
}
void choices(QComboBox* box, const QStringList& labels) {
    QSignalBlocker guard(box);
    const QString previous=box->currentText();
    box->clear(); box->addItems(labels);
    if (box->findText(previous)>=0) box->setCurrentText(previous);
}
}

ResultsPanel::ResultsPanel(QWidget* parent):QWidget(parent) {
    Q_INIT_RESOURCE(viewer);
    setObjectName("resultsPanel");
    auto layout=new QVBoxLayout(this);
    auto top=new QHBoxLayout;
    auto open=new QPushButton(uiText("打开计算结果…"));
    open->setObjectName("openResults");
    connect(open,&QPushButton::clicked,this,&ResultsPanel::openRequested);
    auto openFolder=new QPushButton(uiText("打开运行目录…"));
    openFolder->setObjectName("openResultFolder");
    connect(openFolder,&QPushButton::clicked,this,[this]{
        const QString path=QFileDialog::getExistingDirectory(this,uiText("打开运行结果目录"),directory);
        if(!path.isEmpty())emit openPathRequested(path);
    });
    d1sButton=new QPushButton(uiText("查看 D1S 各时刻响应…"));d1sButton->setObjectName("openCorrectedD1s");
    connect(d1sButton,&QPushButton::clicked,this,[this]{emit openPathRequested(QDir(directory).filePath("d1s-responses.csv"));});
    folderButton=new QPushButton(uiText("结果目录"));
    connect(folderButton,&QPushButton::clicked,this,[this]{
        if (!directory.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
    });
    saveButton=new QPushButton(uiText("导出数据…"));
    saveButton->setObjectName("exportResults");
    connect(saveButton,&QPushButton::clicked,this,[this]{
        const bool mesh=field()["axes"].isArray();
        QString filter=mesh?uiText("ParaView 网格 (*.vtk);;数据表 (*.csv)"):uiText("ParaView 按 bin 序号 (*.vtk);;数据表 (*.csv)");
        QFileDialog dialog(this,uiText("导出所选响应"),directory,filter);
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("vtk");
        connect(&dialog,&QFileDialog::filterSelected,&dialog,[&dialog](const QString& selected){
            dialog.setDefaultSuffix(selected.contains("*.vtk")?"vtk":"csv");
        });
        if(dialog.exec()==QDialog::Accepted && !dialog.selectedFiles().isEmpty())
            exportFile(dialog.selectedFiles().first());
    });
    top->addWidget(open);top->addWidget(openFolder);top->addWidget(d1sButton);top->addWidget(folderButton);top->addWidget(saveButton);top->addStretch();layout->addLayout(top);

    stageBox=new QWidget;
    auto stages=new QHBoxLayout(stageBox); stages->setContentsMargins(0,0,0,0);
    stageLabel=new QLabel(uiText("冷却时刻"));stages->addWidget(stageLabel); photonTime=new QComboBox; photonTime->setObjectName("r2sPhotonTimes");
    stages->addWidget(photonTime,1); layout->addWidget(stageBox);stageBox->hide();
    connect(photonTime,&QComboBox::currentIndexChanged,this,[this]{
        if(metadata["workflow"]=="D1S"){
            table->setRowCount(0);
            refreshTallies();
            return;
        }
        auto path=photonTime->currentData().toString();
        if (!path.isEmpty()) startFile(path);
        else {stopWorker();clearData();status->setText(uiText("该时刻没有衰变光子响应。"));}
    });

    auto filters=new QHBoxLayout;
    auto combo=[&](QHBoxLayout* row,const QString& label,const char* name){
        row->addWidget(new QLabel(label));auto box=new QComboBox;box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(5);row->addWidget(box,1);return box;
    };
    tally=combo(filters,"Tally","resultTally");score=combo(filters,"Score","resultScore");
    nuclide=combo(filters,uiText("核素"),"resultNuclide");filterBin=combo(filters,uiText("筛选组"),"resultGroup");layout->addLayout(filters);
    auto transform=new QHBoxLayout;
    mode=combo(transform,uiText("显示值"),"resultMode");mode->addItem(uiText("工程量"),"value");mode->addItem(uiText("原始 tally / 源粒子"),"mean");
    mode->addItem(uiText("工程量 × 系数"),"multiply");mode->addItem(uiText("工程量 ÷ 同单位参考值"),"divide");
    reference=new QLineEdit("1");reference->setObjectName("resultReference");reference->setMaximumWidth(125);
    auto validator=new QDoubleValidator(reference);validator->setLocale(QLocale::c());reference->setValidator(validator);
    transform->addWidget(reference);plane=combo(transform,uiText("切面"),"resultPlane");plane->addItems({"XY","XZ","YZ"});
    layer=new QSpinBox;layer->setObjectName("resultLayer");layer->setRange(1,1);layer->setPrefix(uiText("第 "));layer->setSuffix(uiText(" 层"));
    layer->setKeyboardTracking(false);transform->addWidget(layer);
    cut=new QCheckBox(uiText("仅当前切片"));cut->setObjectName("resultSliceOnly");cut->setToolTip(uiText("仅将当前坐标切片用于响应表和导出。三维视图可独立切换显示方式。"));
    transform->addWidget(cut);layout->addLayout(transform);
    sliceInfo=new QLabel;layout->addWidget(sliceInfo);
    views=new QTabWidget;views->setObjectName("resultViews");layout->addWidget(views,1);
    auto tablePage=new QWidget;auto tableLayout=new QVBoxLayout(tablePage);
    table=new QTableWidget(0,14);table->setObjectName("transportResultsTable");
    table->setHorizontalHeaderLabels({"Tally","Score",uiText("核素"),uiText("工程量"),uiText("工程量合成1σ"),uiText("单位"),uiText("工程量相对误差"),uiText("输运分量1σ"),uiText("体积分量1σ"),uiText("原统计状态"),uiText("筛选范围"),uiText("原始均值"),uiText("原始1σ"),uiText("原始相对误差")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableLayout->addWidget(table);auto pager=new QHBoxLayout;pager->addWidget(new QLabel(uiText("页码")));
    page=new QSpinBox;page->setObjectName("resultPage");page->setRange(1,1);page->setKeyboardTracking(false);pager->addWidget(page);
    summary=new QLabel;pager->addWidget(summary,1);tableLayout->addLayout(pager);views->addTab(tablePage,uiText("响应表"));
    charts=new QStackedWidget;plot=new ResultPlot;mesh=new MeshExplorer;
    charts->addWidget(plot);charts->addWidget(mesh);views->addTab(charts,uiText("三维 / 切面 / 曲线"));
    auto info=new QSplitter(Qt::Horizontal);
    auto infoColumn=[info](const QString& title,const char* name){
        auto col=new QWidget;auto box=new QVBoxLayout(col);box->addWidget(new QLabel(title));
        auto edit=new QPlainTextEdit;edit->setObjectName(name);edit->setReadOnly(true);
        box->addWidget(edit,1);info->addWidget(col);return edit;
    };
    readable=infoColumn(uiText("计算摘要与当前显示值"),"normalizationSummary");
    details=infoColumn(uiText("原始元数据 JSON"),"normalizationJson");
    views->addTab(info,uiText("计算与归一化信息"));
    auto activation=new QWidget;auto al=new QVBoxLayout(activation);auto ab=new QHBoxLayout;
    activationCell=combo(ab,uiText("活化栅元"),"activationCell");activationMetric=new QComboBox;
    activationMetric->addItem(uiText("活度 / Bq"),"activityBq");activationMetric->addItem(uiText("衰变热 / W"),"decayHeatW");
    ab->addWidget(activationMetric);al->addLayout(ab);activationTable=new QTableWidget(0,6);
    activationTable->setObjectName("activationResultsTable");activationTable->setHorizontalHeaderLabels({uiText("步末"),uiText("累计时间 / s"),"Cell ID",uiText("体积 / cm³"),uiText("活度 / Bq"),uiText("衰变热 / W")});
    activationTable->setEditTriggers(QAbstractItemView::NoEditTriggers);al->addWidget(activationTable);
    activationGraph=new ResultPlot;activationGraph->timeSeries=true;al->addWidget(activationGraph);views->addTab(activation,uiText("活化 / 冷却"));views->setTabVisible(3,false);
    rawView=new RawResultsView;views->addTab(rawView,uiText("原始文件"));views->setTabVisible(4,false);
    connect(rawView,&RawResultsView::requested,this,[this](QString path,qint64 offset){
        if(!worker||worker->state()!=QProcess::Running)return;
        QJsonObject req{{"action","raw"},{"path",path},{"offset",offset},{"seq",++rawSequence}};
        worker->write(QJsonDocument(req).toJson(QJsonDocument::Compact)+"\n");
    });
    status=new QLabel;status->setObjectName("resultStatus");status->setWordWrap(true);status->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(status);
    for (auto c:{activationCell,activationMetric}) connect(c,&QComboBox::currentIndexChanged,this,&ResultsPanel::refreshActivation);
    for (auto c:{tally,score,nuclide}) connect(c,&QComboBox::currentIndexChanged,this,&ResultsPanel::refreshFields);
    for (auto c:{filterBin,plane}) connect(c,&QComboBox::currentIndexChanged,this,&ResultsPanel::setGeometryRange);
    auto resetPage=[this]{QSignalBlocker b(page);page->setValue(1);requestPage();};
    connect(mesh,&MeshExplorer::thresholdChanged,this,resetPage);
    connect(cut,&QCheckBox::toggled,this,resetPage);connect(layer,&QSpinBox::valueChanged,this,resetPage);
    connect(page,&QSpinBox::valueChanged,this,&ResultsPanel::requestPage);
    connect(reference,&QLineEdit::editingFinished,this,resetPage);
    connect(mode,&QComboBox::currentIndexChanged,this,[this,resetPage]{
        bool divide=mode->currentData()=="divide";
        reference->setEnabled(divide||mode->currentData()=="multiply");
        reference->setToolTip(divide?uiText("固定参考值与工程量单位相同，结果为无量纲比值。"):uiText("无量纲固定系数，同时作用于数值和标准误差。"));
        resetPage();
    });
    connect(table,&QTableWidget::cellDoubleClicked,this,[this](int row,int){
        if (auto item=table->item(row,0)) {int id=item->data(Qt::UserRole).toInt(); if (id>0) emit cellSelected(id);}
    });
    clearData();status->setText(uiText("打开 OpenMC 原始输出或 Studio 结果文件。"));
#ifdef Q_OS_WIN
    setRuntime(true,"Ubuntu-24.04","python3");
#else
    setRuntime(false,{},"python3");
#endif
}
ResultsPanel::~ResultsPanel(){stopWorker();}
QString ResultsPanel::fileFilter(){return uiText("计算结果 (*.h5 *.hdf5 *.out *.log *.txt results.json workflow-results.json activation-results.json solver-results.json d1s-responses.csv d1s-time-factors.json run-manifest.json);;D1S 时间修正响应 (d1s-responses.csv solver-results.json d1s-time-factors.json);;OpenMC 原始输出 (*.h5 *.hdf5 *.out *.log *.txt);;Studio 结果 (*.json)");}
void ResultsPanel::setRuntime(bool wsl,QString distribution,QString interpreter){
#ifdef Q_OS_WIN
    useWsl=wsl;
#else
    Q_UNUSED(wsl);
    useWsl=false;
#endif
    distro=distribution;
    python=interpreter;
}
void ResultsPanel::stopWorker(){
    if (!worker) return;
    auto prior=worker;worker=nullptr;disconnect(prior,nullptr,this,nullptr);
    prior->closeWriteChannel();
    // Let the worker close its database and remove the temporary directory on EOF.
    if (prior->state()==QProcess::NotRunning) prior->deleteLater();
    else {
        prior->setParent(qApp);
        connect(prior,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),prior,&QObject::deleteLater);
    }
}
void ResultsPanel::clearData(){
    d1sButton->hide();
    metadata={};readable->clear();initialView=true;gridKey.clear();mesh->clear();views->setTabVisible(4,false);++rawSequence;
    fields={};++sequence;pendingExport.clear();
    for (auto c:{tally,score,nuclide,filterBin}){QSignalBlocker b(c);c->clear();}
    table->setRowCount(0);summary->clear();details->clear();sliceInfo->clear();saveButton->setEnabled(false);
    plot->series={};plot->update();
    {QSignalBlocker b(page);page->setRange(1,1);}
    for (QWidget* c:QList<QWidget*>{layer,plane,cut,reference}) c->setEnabled(false);
    {QSignalBlocker b(mode);mode->setCurrentIndex(0);}
    qobject_cast<QStandardItemModel*>(mode->model())->item(mode->findData("mean"))->setEnabled(true);
    for(int col:{9,11,12,13})table->setColumnHidden(col,false);
    {QSignalBlocker b(reference);reference->setText("1");}
}
void ResultsPanel::clearWorkflow(){
    QSignalBlocker b(photonTime);
    stageLabel->setText(uiText("冷却时刻"));photonTime->setObjectName("r2sPhotonTimes");
    stageBox->hide();photonTime->clear();activationReport={};activationTable->setRowCount(0);
    activationGraph->series={};activationGraph->update();views->setTabVisible(3,false);
}
void ResultsPanel::load(QString folder){openFile(folder);}
void ResultsPanel::openFile(const QString& path){
    const QFileInfo info(path);
    const QDir folder=info.isDir()?QDir(path):info.absoluteDir();
    const QString name=info.fileName();
    if(info.isDir() || name=="run-manifest.json"){
        for(const auto* file:{"d1s-responses.csv","workflow-results.json","activation-results.json","results.json","results/results.json"}){
            if(QFileInfo(folder.filePath(file)).isFile()){openFile(folder.filePath(file));return;}
        }
        if(readJson(folder.filePath("solver-results.json"))["task"]=="solver-d1s"){
            openFile(folder.filePath("solver-results.json"));return;
        }
        const auto points=folder.entryList({"statepoint*.h5"},QDir::Files,QDir::Time);
        if(!points.isEmpty()){openFile(folder.filePath(points.first()));return;}
        stopWorker();clearWorkflow();clearData();directory=folder.absolutePath();inputFile=info.absoluteFilePath();
        status->setText(uiText("此运行目录没有可查看的响应文件。"));return;
    }
    if(name=="activation-results.json" || name=="workflow-results.json"){loadWorkflow(folder.absolutePath());return;}
    clearWorkflow();
    inputFile=info.absoluteFilePath();
    if(name=="d1s-time-factors.json" || (name=="solver-results.json" && readJson(path)["task"]=="solver-d1s"))
        inputFile=folder.absoluteFilePath("d1s-responses.csv");
    startFile(inputFile);
}
void ResultsPanel::startFile(const QString& path){
    stopWorker();clearData();
    directory=QFileInfo(path).absolutePath();currentSource=QFileInfo(path).absoluteFilePath();
    d1sButton->setVisible(QFileInfo(path).fileName().startsWith("statepoint") && QFileInfo(QDir(directory).filePath("d1s-responses.csv")).isFile());
    if(!QFileInfo(path).isFile()){status->setText(uiText("找不到结果文件：")+path);return;}
    if(!scripts.isValid()){status->setText(uiText("无法创建结果查看器临时目录。"));return;}
    for(const QString name:{"result_viewer.py","viewer_raw.py","viewer_d1s.py","neutronics_results.py","neutronics.py","runtime_support.py","source_result_tools.py","solver_tasks.py"}){
        auto dest=scripts.filePath(name);
        if(!QFileInfo::exists(dest) && !QFile::copy(":/scripts/"+name,dest)){status->setText(uiText("无法准备读取程序：")+name);return;}
    }
    QString native=QStandardPaths::findExecutable("python");
    if(native.isEmpty()) native=QStandardPaths::findExecutable("python3");
    bool h5=path.endsWith(".h5",Qt::CaseInsensitive)||path.endsWith(".hdf5",Qt::CaseInsensitive);
    workerWsl=useWsl&&(h5||native.isEmpty());
    const auto unc=QRegularExpression(R"(^//(?:wsl\.localhost|wsl\$)/([^/]+)/)",QRegularExpression::CaseInsensitiveOption).match(QDir::fromNativeSeparators(path));
    if(workerWsl && unc.hasMatch() && unc.captured(1).compare(distro,Qt::CaseInsensitive)!=0){
        status->setText(uiText("文件位于 ")+unc.captured(1)+uiText("，当前读取环境为 ")+distro+uiText("。请选择文件所在的发行版，或从 Windows 磁盘打开。"));return;
    }
    QString interpreter=(h5||native.isEmpty())?python:native;
    auto runtimePath=[this](QString p){return workerWsl?toWslPath(p):p;};
    QStringList args={"-X","utf8","-u",runtimePath(scripts.filePath("result_viewer.py")),runtimePath(QFileInfo(path).absoluteFilePath()),"--grid-dir",runtimePath(scripts.path())};
    QString program=interpreter;
    if(workerWsl){args=QStringList{"-d",distro,"--exec",python}+args;program="wsl.exe";}
    worker=new QProcess(this);
    // Avoid inheriting Qt's SUBST build drive as the WSL current directory.
    worker->setWorkingDirectory(QDir::tempPath());
    errors.clear();
    connect(worker,&QProcess::readyReadStandardError,this,[this]{errors=(errors+QString::fromUtf8(worker->readAllStandardError())).right(4096);});
    connect(worker,&QProcess::readyReadStandardOutput,this,[this]{
        while(worker->canReadLine()){
            auto replyDoc=QJsonDocument::fromJson(worker->readLine());
            if(replyDoc.isObject())reply(replyDoc.object());
        }
    });
    connect(worker,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart)status->setText(uiText("结果读取程序启动失败。请检查 Python 环境。 ")+worker->errorString());
    });
    connect(worker,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus end){
        if(code||end==QProcess::CrashExit){clearData();status->setText(uiText("读取失败：")+errors.trimmed());}
    });
    status->setText(uiText("正在读取完整响应数据…  ")+QFileInfo(path).fileName());
    worker->start(program,args);
}
QJsonObject ResultsPanel::field()const{
    int i=filterBin->currentData().toInt();
    return filterBin->currentIndex()>=0&&i>=0&&i<fields.size()?fields[i].toObject():QJsonObject{};
}
void ResultsPanel::refreshTallies(){
    const bool timed=metadata["workflow"]=="D1S";
    QSet<int> visible;
    if(timed)for(auto v:fields){
        auto f=v.toObject();
        if(f["timeIndex"].toInt()==photonTime->currentData().toInt())visible.insert(f["tally"].toInt());
    }
    QSignalBlocker block(tally);auto previous=tally->currentData();tally->clear();
    for(auto v:metadata["tallies"].toArray()){
        auto t=v.toObject();int id=t["id"].toInt();
        if(!timed||visible.contains(id))tally->addItem(QString::number(id)+" · "+t["name"].toString(),id);
    }
    int index=tally->findData(previous);if(index>=0)tally->setCurrentIndex(index);
    refreshFields();
}
void ResultsPanel::refreshFields(){
    QStringList scores,nuclides;
    const auto selected=[this](const QJsonObject& f){return f["tally"].toInt()==tally->currentData().toInt()&&
        (!f.contains("timeIndex") || f["timeIndex"].toInt()==photonTime->currentData().toInt());};
    for(auto v:fields){auto f=v.toObject();if(selected(f)&&!scores.contains(f["score"].toString()))scores<<f["score"].toString();}
    choices(score,scores);
    for(auto v:fields){auto f=v.toObject();if(selected(f)&&f["score"]==score->currentText()&&!nuclides.contains(f["nuclide"].toString()))nuclides<<f["nuclide"].toString();}
    choices(nuclide,nuclides);
    QSignalBlocker b(filterBin);auto previous=filterBin->currentData();filterBin->clear();
    for(auto v:fields){auto f=v.toObject();if(selected(f)&&f["score"]==score->currentText()&&f["nuclide"]==nuclide->currentText())filterBin->addItem(displayGroup(f),f["id"].toInt());}
    const int previousIndex=filterBin->findData(previous);
    if(previousIndex>=0)filterBin->setCurrentIndex(previousIndex);
    filterBin->setToolTip(filterBin->currentText());setGeometryRange();
}
void ResultsPanel::setGeometryRange(){
    auto axes=field()["axes"].toArray();bool mesh=axes.size()==3;
    plane->setEnabled(mesh);cut->setEnabled(mesh);layer->setEnabled(mesh);
    int axis=plane->currentIndex()==0?2:plane->currentIndex()==1?1:0;
    QSignalBlocker b(layer),c(page);
    layer->setRange(1,mesh?axes[axis].toArray().size()-1:1);page->setValue(1);requestPage();
}
void ResultsPanel::send(QJsonObject req){
    if(!worker||field().isEmpty()||worker->state()!=QProcess::Running)return;
    req["field"]=field()["id"];req["mode"]=mode->currentData().toString();req["reference"]=reference->isEnabled()?reference->text():QStringLiteral("1");
    req["slice"]=cut->isEnabled()&&cut->isChecked();req["plane"]=plane->currentText();req["layer"]=layer->value();
    if(field()["axes"].isArray())req["threshold"]=mesh->threshold();
    req["page"]=page->value()-1;req["seq"]=++sequence;
    worker->write(QJsonDocument(req).toJson(QJsonDocument::Compact)+"\n");
}
QString ResultsPanel::fieldKey() const{
    return QString::number(field()["id"].toInt())+"/"+mode->currentData().toString()+"/"+(reference->isEnabled()?reference->text():QString("1"));
}
void ResultsPanel::requestPage(){
    auto axes=field()["axes"].toArray();
    if(gridKey!=fieldKey()){
        mesh->clear();gridKey.clear();
    }
    charts->setCurrentWidget(axes.size()==3?static_cast<QWidget*>(mesh):plot);
    if(axes.size()==3){
        mesh->setPlane(plane->currentText(),layer->value());
        int axis=plane->currentIndex()==0?2:plane->currentIndex()==1?1:0;
        auto edges=axes[axis].toArray();int i=layer->value()-1;
        auto text=QString(uiText("%1 = %2 cm    范围 %3 至 %4 cm")).arg(QString("XYZ").at(axis)).arg((edges.at(i).toDouble()+edges.at(i+1).toDouble())/2,0,'g',9).arg(edges.at(i).toDouble()).arg(edges.at(i+1).toDouble());
        if(field()["localFrame"].toBool())text+=uiText("    旧报告采用网格局部坐标。模型坐标请打开原 statepoint。");
        sliceInfo->setText(text);
    }else sliceInfo->setText(field().isEmpty()?QString():uiText("此响应按 bin 序号导出 VTK 或 CSV。VTK 横轴为序号。"));
    if(!field().isEmpty()){status->setText(uiText("正在读取所选响应…"));saveButton->setEnabled(false);}
    send({{"action","query"},{"pixels",false},{"grid",axes.size()==3 && gridKey.isEmpty()}});
}
void ResultsPanel::exportFile(const QString& filename){
    if(!saveButton->isEnabled()||filename.isEmpty()||!pendingExport.isEmpty())return;
    pendingExport=QFileInfo(filename).absoluteFilePath();
    status->setText(uiText("正在导出…"));saveButton->setEnabled(false);
    send({{"action","export"},{"output",workerWsl?toWslPath(pendingExport):pendingExport}});
}
void ResultsPanel::reply(const QJsonObject& m){
    auto kind=m["kind"].toString();
    if(kind=="rawOpen"){
        rawView->showPage(m["page"].toObject());views->setTabVisible(4,true);views->setCurrentWidget(rawView);
        status->setText(m["filetype"]=="statepoint"?uiText("已打开原始 statepoint，正在读取 tally…"):uiText("已打开原始输出文件   ")+currentSource);return;
    }
    if(kind=="rawOnly"){status->setText(uiText("可浏览原始文件。Tally 读取信息   ")+StudioLanguage::diagnosticText(m["error"].toString()));return;}
    if(kind=="raw" || (kind=="error" && m["action"]=="raw")){
        if(m["seq"].toInt()==rawSequence){
            if(kind=="raw")rawView->showPage(m);else status->setText(StudioLanguage::diagnosticText(m["error"].toString()));
        }
        return;
    }
    if(kind=="catalog"){
        fields=m["fields"].toArray();auto meta=m["metadata"].toObject();
        metadata=meta;details->setPlainText(QJsonDocument(meta).toJson(QJsonDocument::Indented));updateMetadata();
        if(meta["workflow"]=="D1S"){
            stageLabel->setText(uiText("D1S 计算时刻"));photonTime->setObjectName("d1sTimes");
            QSignalBlocker block(photonTime);photonTime->clear();
            for(auto item:meta["times"].toArray()){
                auto t=item.toObject();QString text=QString(uiText("第 %1 步末 · 累计 %2 s")).arg(t["timeIndex"].toInt()).arg(t["timeSeconds"].toDouble(),0,'g',15);
                if(t["stage"]=="irradiation")text+=uiText(" · 辐照");
                if(t.contains("coolingSeconds"))text+=QString(uiText(" · 冷却 %1 s")).arg(t["coolingSeconds"].toDouble(),0,'g',15);
                photonTime->addItem(text,t["timeIndex"].toInt());
            }
            stageBox->show();qobject_cast<QStandardItemModel*>(mode->model())->item(mode->findData("mean"))->setEnabled(false);
            for(int col:{9,11,12,13})table->setColumnHidden(col,true);
        }
        if(fields.isEmpty())status->setText(uiText("已读取 statepoint。文件没有 tally 响应。"));
        else refreshTallies();return;
    }
    if(kind=="export"){
        auto path=pendingExport;pendingExport.clear();status->setText(uiText("已导出：")+path);saveButton->setEnabled(true);emit exportFinished(path);return;
    }
    if(kind=="error"){
        bool exporting=m["action"]=="export";
        if(exporting)pendingExport.clear();
        if(m["seq"].toInt()==sequence){
            if(!exporting){table->setRowCount(0);plot->series={};plot->update();summary->clear();}
            saveButton->setEnabled(exporting);status->setText(StudioLanguage::diagnosticText(m["error"].toString()));
        }
        return;
    }
    if(kind!="query")return;
    const QString gridName=m["gridFile"].toString();
    const bool hasGrid=gridName.startsWith("field-") && gridName.endsWith(".f64") && QFileInfo(gridName).fileName()==gridName;
    const QString gridPath=hasGrid?scripts.filePath(gridName):QString();
    if(m["seq"].toInt()!=sequence){if(hasGrid)QFile::remove(gridPath);return;}
    auto rows=m["rows"].toArray();auto f=field();QString unit=m["unit"].toString();
    table->setRowCount(rows.size());
    for(int i=0;i<rows.size();++i){
        auto r=rows[i].toObject();QStringList values{QString::number(f["tally"].toInt()),f["score"].toString(),f["nuclide"].toString(),number(r["value"]),number(r["valueStd"]),unit,number(r["valueRelativeError"]),number(r["valueStdTransport"]),number(r["valueStdVolume"]),r["quality"].toString(),r["bin"].toString(),number(r["mean"]),number(r["std"]),number(r["relativeError"])};
        for(int c=0;c<values.size();++c){auto item=new QTableWidgetItem(values[c]);if(!c)item->setData(Qt::UserRole,r["cellId"].toInt());table->setItem(i,c,item);}
    }
    int count=m["count"].toInt();{QSignalBlocker b(page);page->setRange(1,qMax(1,(count+249)/250));page->setValue(m["page"].toInt()+1);}
    summary->setText(QString(uiText("共 %1 行   每页 250 行")).arg(count));
    bool raw=mode->currentData()=="mean";bool base=mode->currentData()=="value";
    bool d1s=metadata["workflow"]=="D1S";
    table->horizontalHeaderItem(3)->setText(base?(d1s?uiText("D1S 修正值"):uiText("工程量")):raw?uiText("原始均值"):uiText("处理值"));table->horizontalHeaderItem(4)->setText(base?(d1s?uiText("修正值 1σ"):uiText("工程量合成1σ")):raw?uiText("原始1σ"):uiText("处理值 1σ"));
    table->horizontalHeaderItem(6)->setText(base?uiText("工程量相对误差"):uiText("相对误差"));
    auto axes=f["axes"].toArray();
    if(axes.size()==3 && gridKey!=fieldKey()){
        QFile file(gridPath);const auto cells=f["count"].toInteger();
        if(!hasGrid||cells<=0||!file.open(QIODevice::ReadOnly)||file.size()!=cells*qint64(sizeof(double))){
            status->setText(uiText("未能读取完整的三维网格数据。"));return;
        }
        QVector<double> values(cells);
        const bool ok=file.read(reinterpret_cast<char*>(values.data()),file.size())==cells*qint64(sizeof(double));
        file.close();file.remove();
        if(!ok){status->setText(uiText("三维网格文件读取中断。"));return;}
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
        qFromLittleEndian<quint64>(values.constData(),cells,values.data());
#endif
        mesh->setGrid({numbers(axes[0].toArray()),numbers(axes[1].toArray()),numbers(axes[2].toArray())},std::move(values),unit);
        gridKey=fieldKey();
    }else if(hasGrid)QFile::remove(gridPath);
    if(axes.isEmpty()){plot->series=rows;plot->unit=unit;plot->update();}
    if(initialView){views->setCurrentIndex(axes.size()==3?1:0);initialView=false;}
    updateMetadata(rows.isEmpty()?QJsonObject{}:rows.first().toObject());
    saveButton->setEnabled(count>0 && pendingExport.isEmpty());
    status->setText(QString(uiText("已读取 %1 个响应 bin   ·   %2")).arg(f["count"].toInt()).arg(f["name"].toString()));emit dataReady();
}
void ResultsPanel::updateMetadata(QJsonObject row){
    QStringList lines;
    lines<<uiText("输入文件   ")+QDir::toNativeSeparators(currentSource);
    if(!d1sButton->isHidden())lines<<uiText("此 statepoint 保存了输运 tally。点击“查看 D1S 各时刻响应”可读取时间修正后的数值。");
    if(metadata["workflow"]=="D1S")lines<<uiText("D1S 时间修正响应   ")+photonTime->currentText()
        <<uiText("数值和 1σ 来自 d1s-responses.csv。空白误差分量显示为 —。");
    if(metadata.contains("statepoint"))lines<<uiText("原始 statepoint   ")+metadata["statepoint"].toString();
    if(metadata.contains("projectMetadata"))lines<<uiText("工程参数   ")+metadata["projectMetadata"].toString();
    auto run=metadata["runMode"].toString();
    if(!run.isEmpty())lines<<""<<uiText("计算条件")<<uiText("运行模式   ")+(run=="fixed source"?QString(uiText("固定源")):run=="eigenvalue"?QString(uiText("本征值")):run);
    if(metadata.contains("particles"))lines<<uiText("每批粒子数   ")+QString::number(metadata["particles"].toInteger());
    if(metadata.contains("batches"))lines<<uiText("已计算批数   ")+QString::number(metadata["batches"].toInteger());
    if(metadata.contains("keff")){auto k=metadata["keff"].toObject();lines<<"k-effective   "+number(k["mean"])+" ± "+number(k["std"]);}
    if(metadata.contains("totalRows"))lines<<uiText("响应总数   ")+QString::number(metadata["totalRows"].toInteger());
    auto norm=metadata["normalization"].toObject();
    if(metadata.contains("normalization")){
        lines<<""<<uiText("工程归一化");
        auto rate=norm["sourceRate"];
        lines<<(rate.toDouble()>0?uiText("归一化源强   ")+number(rate)+uiText(" 粒子/s"):QString(uiText("未提供有效的物理源强，单位见所选响应。")));
        if(metadata.contains("decayPhotonNormalization"))lines<<uiText("衰变光子响应使用该冷却时刻的光子发射率。");
        if(metadata.contains("powerNormalization"))lines<<uiText("本征值响应使用功率归一化。");
        if(metadata.contains("plasmaSourceNormalization"))lines<<uiText("源强采用等离子体发射率积分。");
    }
    const auto f=field();
    if(!f.isEmpty()){
        lines<<""<<uiText("当前响应")<<QString("Tally %1   %2").arg(f["tally"].toInt()).arg(f["name"].toString());
        lines<<f["score"].toString()+" · "+f["nuclide"].toString();
        if(!f["group"].toString().isEmpty())lines<<f["group"].toString();
        QString operation=mode->currentData().toString();
        QString unit=operation=="divide"?"1":operation=="mean"?"OpenMC/source":f["unit"].toString();
        lines<<uiText("显示值   ")+mode->currentText()+(reference->isEnabled()?"   "+reference->text():QString())<<uiText("显示单位   ")+unit;
        if(row["volumeCm3"].isDouble()){
            QString vol=number(row["volumeCm3"]);
            if(row["volumeStdCm3"].isDouble())vol+=" ± "+number(row["volumeStdCm3"])+"（1σ）";
            lines<<uiText("本页首行归一化体积   ")+vol+" cm³";
        }
        if(row["valueStd"].isDouble())lines<<uiText("本页首行显示值   ")+number(row["value"])+" ± "+number(row["valueStd"])+" "+unit+"（1σ）";
        if(row["valueStdVolume"].isDouble())lines<<uiText("本页首行的体积误差分量   ")+number(row["valueStdVolume"])+" "+unit;
    }
    if(metadata.contains("statisticalMeaning"))lines<<""<<uiText("统计误差")<<uiText("原始 1σ 表示 tally 均值的标准误差。工程量若使用带误差的体积，按独立估计传播输运与体积误差。源强、活化库存与核数据误差未计入。");
    if(metadata.contains("rows") && !metadata.contains("tallies"))lines<<QString(uiText("活化 / 冷却记录   %1 条")).arg(metadata["rows"].toArray().size());
    for(auto v:metadata["warnings"].toArray())lines<<""<<uiText("计算提示   ")+v.toString();
    readable->setPlainText(lines.join('\n'));
}
void ResultsPanel::loadWorkflow(QString folder){
    stopWorker();clearData();clearWorkflow();directory=folder;
    inputFile=QDir(folder).absoluteFilePath("workflow-results.json");
    if(!QFileInfo::exists(inputFile))inputFile=QDir(folder).absoluteFilePath("activation-results.json");
    activationReport=readJson(QDir(folder).filePath("activation-results.json"));auto workflow=readJson(QDir(folder).filePath("workflow-results.json"));
    if(activationReport.isEmpty()&&workflow.isEmpty()){status->setText(uiText("无法读取活化或冷却结果。"));return;}
    views->setTabVisible(3,true);
    {QSignalBlocker b(photonTime);
        for(auto v:workflow["photonStages"].toArray()){auto s=v.toObject();
            QString file=QDir(folder).filePath(QString("activation-workflow/photon_transport/time_%1/results/results.json").arg(s["timeIndex"].toInt()));
            photonTime->addItem(QString(uiText("步 %1 · %2 s · %3 photon/s")).arg(s["timeIndex"].toInt()).arg(s["timeSeconds"].toDouble()).arg(s["photonRate"].toDouble()),s.contains("statepoint")?file:QString());}}
    stageBox->setVisible(photonTime->count()>0);
    auto rows=activationReport["rows"].toArray();QSet<int> cells;activationTable->setRowCount(rows.size());
    QStringList keys{"timeIndex","timeSeconds","cellId","volumeCm3","activityBq","decayHeatW"};
    for(int i=0;i<rows.size();++i){auto r=rows[i].toObject();cells.insert(r["cellId"].toInt());
        for(int j=0;j<keys.size();++j)activationTable->setItem(i,j,new QTableWidgetItem(number(r[keys[j]])));}
    {QSignalBlocker b(activationCell);activationCell->clear();auto ids=cells.values();std::sort(ids.begin(),ids.end());for(int id:ids)activationCell->addItem(QString::number(id),id);}
    refreshActivation();
    auto path=photonTime->currentData().toString();if(!path.isEmpty())startFile(path);
    else {views->setCurrentIndex(3);status->setText(uiText("已读取活化 / 冷却结果。"));metadata=activationReport;currentSource=inputFile;updateMetadata();details->setPlainText(QJsonDocument(activationReport).toJson());}
}
void ResultsPanel::refreshActivation(){
    QJsonArray rows;for(auto v:activationReport["rows"].toArray()){auto r=v.toObject();if(r["cellId"].toInt()==activationCell->currentData().toInt())rows.append(QJsonObject{{"timeSeconds",r["timeSeconds"]},{"value",r[activationMetric->currentData().toString()]}});}
    activationGraph->series=rows;activationGraph->unit=activationMetric->currentText();activationGraph->update();
}

