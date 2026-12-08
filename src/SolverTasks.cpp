#include "StudioLanguage.h"
#include "SolverTasks.h"
#include "IrradiationSchedule.h"

namespace {
QTableWidget *table(const QStringList &headers) {
    auto *t=new QTableWidget(0,headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->setVisible(false);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setMinimumHeight(125);
    return t;
}
QLabel *hint(const QString &message) {
    auto *label=new QLabel(message);
    label->setWordWrap(true);
    return label;
}
QTableWidgetItem *readonly(QString text) {
    auto *item=new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}
QString itemText(const QTableWidget *t,int row,int col) {
    auto *item=t->item(row,col);
    return item?item->text().trimmed():QString();
}
QJsonValue numberText(QString value) {
    bool ok=false;
    double number=value.toDouble(&ok);
    // Keep invalid text visible after reopening and allow the driver to
    // explain the field error instead of silently converting it to zero.
    return ok?QJsonValue(number):QJsonValue(value);
}
QString display(const QJsonValue &v) {
    return v.isDouble()?QString::number(v.toDouble(),'g',12):v.toVariant().toString();
}
}

QFormLayout *SolverTasks::page(const QString &title) {
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *body=new QWidget;
    auto *form=new QFormLayout(body);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(10,8,10,10);
    form->setAlignment(Qt::AlignTop);
    scroll->setWidget(body);
    pages->addTab(scroll,title);
    return form;
}
QCheckBox *SolverTasks::check(QFormLayout *form,QString key,QString title) {
    auto *box=new QCheckBox(title);
    box->setObjectName(key); controls[key]=box;
    form->addRow(box);
    connect(box,&QCheckBox::toggled,this,&SolverTasks::changed);
    return box;
}
QLineEdit *SolverTasks::pathField(QFormLayout *form,QString key,QString title,QString filter) {
    auto *line=new QLineEdit;
    controls[key]=line; line->setObjectName(key);
    auto *row=new QHBoxLayout;
    auto *choose=new QPushButton(uiText("浏览…"));
    row->addWidget(line); row->addWidget(choose);
    form->addRow(title,row);
    connect(line,&QLineEdit::textChanged,this,&SolverTasks::changed);
    connect(choose,&QPushButton::clicked,this,[this,line,title,filter]{
        auto path=QFileDialog::getOpenFileName(this,title,line->text(),filter);
        if(!path.isEmpty()) line->setText(QDir::fromNativeSeparators(path));
    });
    return line;
}
void SolverTasks::number(QFormLayout *form,QString key,QString title,double value,bool integer,double minimum) {
    if(integer) {
        auto *spin=new QSpinBox;
        spin->setRange(int(minimum),1000000000); spin->setValue(int(value));
        controls[key]=spin; spin->setObjectName(key); form->addRow(title,spin);
        connect(spin,&QSpinBox::valueChanged,this,&SolverTasks::changed);
    } else {
        auto *spin=new QDoubleSpinBox;
        spin->setDecimals(6); spin->setRange(minimum,1.e15); spin->setValue(value);
        controls[key]=spin; spin->setObjectName(key); form->addRow(title,spin);
        connect(spin,&QDoubleSpinBox::valueChanged,this,&SolverTasks::changed);
    }
}
void SolverTasks::choice(QFormLayout *form,QString key,QString title,QList<QPair<QString,QString>> options) {
    auto *combo=new QComboBox;
    for(auto &entry:options) combo->addItem(entry.first,entry.second);
    controls[key]=combo; combo->setObjectName(key); form->addRow(title,combo);
    connect(combo,&QComboBox::currentIndexChanged,this,&SolverTasks::changed);
}
void SolverTasks::vectorField(QFormLayout *form,QString key,QString title,bool integer,double value) {
    auto *layout=new QHBoxLayout;
    for(int axis=0;axis<3;++axis) {
        QString k=key+QString::number(axis);
        layout->addWidget(new QLabel(QString("XYZ").mid(axis,1)));
        if(integer) {
            auto *spin=new QSpinBox;spin->setRange(1,10000);spin->setValue(int(value));
            controls[k]=spin;spin->setObjectName(k);layout->addWidget(spin);
            connect(spin,&QSpinBox::valueChanged,this,&SolverTasks::changed);
        } else {
            auto *spin=new QDoubleSpinBox;spin->setDecimals(5);spin->setRange(-1.e10,1.e10);spin->setValue(value);
            controls[k]=spin;spin->setObjectName(k);layout->addWidget(spin);
            connect(spin,&QDoubleSpinBox::valueChanged,this,&SolverTasks::changed);
        }
    }
    form->addRow(title,layout);
}
void SolverTasks::runButton(QFormLayout *form,QString text,QString task) {
    auto *button=new QPushButton(text);button->setObjectName(task);
    form->addRow(button);
    connect(button,&QPushButton::clicked,this,[this,task]{emit taskRequested(task);});
}

SolverTasks::SolverTasks(QWidget *parent):QWidget(parent) {
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    pages=new QTabWidget;pages->setDocumentMode(true);layout->addWidget(pages);
    auto *mg=page(uiText("多群与射线"));
    check(mg,"useMG",uiText("常规输运和射线任务使用指定多群库"));
    auto *mgPath=pathField(mg,"mgLibrary",uiText("宏观截面库"),uiText("OpenMC MGXS (*.h5 *.hdf5);;所有文件 (*)"));
    runButton(mg,uiText("读取多群库与可选数据集"),"solver-inspect-mg");
    mg->addRow(hint(uiText("材料与宏观数据集的对应关系在“材料与时间表”中设置。未指定多群库时，射线任务先用当前连续能模型生成库。")));
    choice(mg,"generationMethod",uiText("连续能制库方法"),{{uiText("材料通量加权"),"material_wise"},{uiText("随机平板近似"),"stochastic_slab"},{uiText("无限介质近似"),"infinite_medium"}});
    choice(mg,"groupStructure",uiText("能群结构"),{{"CASMO-2","CASMO-2"},{"CASMO-4","CASMO-4"},{"CASMO-8","CASMO-8"},{"CASMO-16","CASMO-16"},{"CASMO-70","CASMO-70"},{"VITAMIN-J-175","VITAMIN-J-175"}});
    number(mg,"mgParticles",uiText("制库每批粒子数"),2000,true,1);
    runButton(mg,uiText("从连续能模型生成 MGXS"),"solver-mgxs");
    number(mg,"rayParticles",uiText("每批射线数"),200,true,1);
    number(mg,"rayInactiveBatches",uiText("非活跃批数"),5,true);
    number(mg,"rayInactive",uiText("非计分射线长度 (cm)"),30,false,0.000001);
    number(mg,"rayActive",uiText("计分射线长度 (cm)"),150,false,0.000001);
    choice(mg,"rayShape",uiText("源区内分布"),{{uiText("常数"),"flat"},{uiText("线性"),"linear"},{uiText("平面线性"),"linear_xy"}});
    mg->addRow(hint(uiText("射线任务输出分区网格通量。FW-CADIS 输出伴随权窗，可在输运页选择用于后续输运。")));
    runButton(mg,uiText("运行随机射线网格通量计算"),"solver-randomray");
    runButton(mg,uiText("生成 FW-CADIS 权窗"),"solver-fw-cadis");

    auto *media=page(uiText("材料与时间表"));
    materialTable=table({uiText("材料"),uiText("宏观数据集"),uiText("密度倍率"),uiText("参与燃耗"),uiText("总有效体积 (cm³)")});
    materialTable->setObjectName("solverMaterialTable");
    media->addRow(materialTable);
    auto *timeHint=hint(uiText("时间表留空时，固定源任务沿用输运页的时间表及步末剂量勾选。本表的有效中子源率等于基准源率乘以相对源强（无量纲，默认 1）。功率燃耗直接使用本步填写的实际功率 W。冷却步填 0。"));
    media->addRow(timeHint);
    historyTable=table({uiText("本步持续时间"),uiText("时间单位\n(s/min/h/d/a)"),uiText("基准源率 (n/s) 或功率 (W)"),uiText("相对源强\n(无量纲)"),uiText("步末剂量")});
    historyTable->setObjectName("solverHistory");
    media->addRow(historyTable);
    auto addRows=[this](QFormLayout *form,QTableWidget *t,QString text,auto add){
        auto *row=new QHBoxLayout;
        auto *append=new QPushButton(text),*drop=new QPushButton(uiText("删除选中行"));
        row->addWidget(append);row->addWidget(drop);row->addStretch();form->addRow(row);
        connect(append,&QPushButton::clicked,this,[this,add]{add();emit changed();});
        connect(drop,&QPushButton::clicked,this,[this,t]{if(t->currentRow()>=0){t->removeRow(t->currentRow());emit changed();}});
    };
    addRows(media,historyTable,uiText("增加时间步"),[this]{appendStep({},historyTable->rowCount()==0);});
    transferTable=table({uiText("类型"),uiText("材料"),uiText("核素或元素"),uiText("速率"),uiText("目标材料")});
    transferTable->setObjectName("solverTransfers");
    media->addRow(hint(uiText("转移按 1/s 填写。外部加料或移除按 g/s 填写单一组分，可用多行输入不同组分。")));
    media->addRow(transferTable);
    addRows(media,transferTable,uiText("增加转移 / 加料"),[this]{appendTransfer();});
    for(auto *t:{materialTable,historyTable,transferTable})
        connect(t,&QTableWidget::itemChanged,this,&SolverTasks::changed);

    auto *meshForm=page(uiText("空间网格"));
    vectorField(meshForm,"dimensions",uiText("每轴网格数"),true,4);
    auto *manual=check(meshForm,"manualBounds",uiText("指定网格边界（默认读取几何包围盒）"));
    vectorField(meshForm,"lower",uiText("下界 (cm)"),false,-10);
    vectorField(meshForm,"upper",uiText("上界 (cm)"),false,10);
    auto boundsState=[this](bool enabled){for(auto prefix:{"lower","upper"})
        for(int axis=0;axis<3;++axis)controls[QString(prefix)+QString::number(axis)]->setEnabled(enabled);};
    connect(manual,&QCheckBox::toggled,this,boundsState);boundsState(false);
    number(meshForm,"volumeSamples",uiText("网格材料体积射线数"),10000,true,1);
    meshForm->addRow(hint(uiText("随机射线的盒源须包住整个几何。网格 R2S 的活化区域须位于已建模空间内，可只选择待活化区域。")));

    auto *burn=page(uiText("燃耗与停机光子"));
    pathField(burn,"chainFile",uiText("核素链（留空沿用输运页）"),uiText("OpenMC chain (*.xml);;所有文件 (*)"));
    choice(burn,"integrator",uiText("输运耦合积分器"),{{uiText("预测法"),"predictor"},{"CE/CM","cecm"}});
    choice(burn,"depletionNorm",uiText("燃耗归一化"),{{uiText("固定中子源率 (n/s)"),"source-rate"},{uiText("裂变 Q 值功率 (W)"),"fission-q"},{uiText("沉积能功率 (W)"),"energy-deposition"}});
    check(burn,"splitRepeated",uiText("按实例拆分重复燃耗材料，等分材料总体积"));
    pathField(burn,"previousResults",uiText("从库存续算（可选）"),uiText("燃耗结果 (*.h5 *.hdf5);;所有文件 (*)"));
    runButton(burn,uiText("按时间步运行输运耦合燃耗"),"solver-depletion");
    burn->addRow(hint(uiText("停机光子任务读取输运页选择的光子时刻及光子 Tally。网格 R2S 保留每个网格材料的活化库存；D1S 用母核时间因子校正计分。")));
    runButton(burn,uiText("运行网格 R2S"),"solver-mesh-r2s");runButton(burn,uiText("运行 D1S"),"solver-d1s");
    burn->addRow(hint(uiText("实例 R2S 按每个栅元实例单独计算辐照通量、库存及光子源。实例号从 0 起算。体积留为采样时使用“空间网格”页的体积采样数。")));
    auto *instanceBar=new QHBoxLayout;
    instanceCells=new QComboBox;instanceCells->setEditable(true);instanceCells->setInsertPolicy(QComboBox::NoInsert);
    instanceCells->setObjectName("solverInstanceCells");instanceCells->lineEdit()->setPlaceholderText(uiText("选择材料栅元或填写 Cell ID"));
    auto *addInstance=new QPushButton(uiText("加入栅元")),*removeInstance=new QPushButton(uiText("删除选中行"));
    instanceBar->addWidget(instanceCells,1);instanceBar->addWidget(addInstance);instanceBar->addWidget(removeInstance);
    burn->addRow(instanceBar);
    instanceTable=table({uiText("栅元 ID"),uiText("实例号"),uiText("已知体积 (cm³)")});instanceTable->setObjectName("solverInstanceTable");
    burn->addRow(instanceTable);
    connect(addInstance,&QPushButton::clicked,this,[this]{
        bool ok=false;int id=instanceCells->currentText().section(' ',0,0).toInt(&ok);
        if(!ok||id<=0){QMessageBox::information(this,uiText("实例 R2S"),uiText("请选择或输入正整数栅元 ID"));return;}
        appendInstance({{"cell",id}});emit changed();
    });
    connect(removeInstance,&QPushButton::clicked,this,[this]{int i=instanceTable->currentRow();if(i>=0){instanceTable->removeRow(i);emit changed();}});
    runButton(burn,uiText("运行嵌套 / 重复栅元实例 R2S"),"solver-instance-r2s");

    auto *kin=page(uiText("本征值"));
    number(kin,"ifpGenerations",uiText("IFP 回溯代数"),5,true,1);
    number(kin,"delayedGroups",uiText("缓发中子群数"),6,true,1);
    qobject_cast<QSpinBox*>(controls["delayedGroups"])->setMaximum(8);
    runButton(kin,uiText("计算有效代时间和缓发中子份额"),"solver-ifp");
    number(kin,"powerW",uiText("总功率 (W)"),1.e6,false,0.000001);
    choice(kin,"powerScore",uiText("全模型能量计分"),{{uiText("局部沉积 heating-local"),"heating-local"},{uiText("耦合沉积 heating"),"heating"},{uiText("裂变能释放 kappa-fission"),"kappa-fission"},{uiText("可回收裂变能 fission-q-recoverable"),"fission-q-recoverable"}});
    runButton(kin,uiText("按总功率换算工程响应"),"solver-power");
    auto *results=page(uiText("任务结果"));
    metrics=table({uiText("计算量"),uiText("值"),uiText("单位")});metrics->setEditTriggers(QAbstractItemView::NoEditTriggers);
    metrics->setObjectName("solverResultMetrics");results->addRow(metrics);
    files=new QListWidget;files->setObjectName("solverResultFiles");results->addRow(uiText("输出文件"),files);
    viewD1s=new QPushButton(uiText("查看各时刻 D1S 响应…"));viewD1s->setObjectName("viewD1sTimes");
    results->addRow(viewD1s);viewD1s->hide();
    connect(viewD1s,&QPushButton::clicked,this,[this]{emit statepointRequested(QDir(resultFolder).filePath("d1s-responses.csv"));});
    useResult=new QPushButton(uiText("将本次 MGXS 应用到当前工程"));useResult->setEnabled(false);results->addRow(useResult);
    connect(files,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem *item){
        QString path=QDir(resultFolder).filePath(item->text());
        if(QFileInfo(path).fileName().startsWith("statepoint") || item->text()=="d1s-responses.csv" || item->text()=="d1s-time-factors.json")
            emit statepointRequested(path);
        else if(!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    });
    connect(useResult,&QPushButton::clicked,this,[this]{
        auto settings=value();
        bool generated=(report["task"]=="solver-mgxs");
        settings["mgLibrary"]=generated?QDir(resultFolder).filePath("mgxs.h5"):report["libraryPath"].toString();
        settings["useMG"]=true;
        if(generated)settings["macroMaterials"]=report["macroMaterials"];
        settings["mgDatasets"]=report["datasets"];
        setValue(settings);pages->setCurrentIndex(1);emit changed();
    });
    connect(mgPath,&QLineEdit::textChanged,this,[this]{
        if(signalsBlocked() || pendingValues["mgDatasets"].toArray().isEmpty())return;
        QSignalBlocker block(this);
        pendingValues["mgDatasets"]=QJsonArray{};
        rebuildMaterials(value());
    });
    defaults=value();
}

void SolverTasks::appendStep(const QJsonObject &entry,bool selected) {
    QSignalBlocker block(historyTable);
    int r=historyTable->rowCount();historyTable->insertRow(r);
    historyTable->setItem(r,0,new QTableWidgetItem(display(entry.value("duration").isUndefined()?QJsonValue(1.):entry.value("duration"))));
    auto *units=new QComboBox;units->addItems({"s","min","h","d","a"});
    units->setCurrentText(entry["unit"].toString("s"));historyTable->setCellWidget(r,1,units);
    connect(units,&QComboBox::currentIndexChanged,this,&SolverTasks::changed);
    historyTable->setItem(r,2,new QTableWidgetItem(entry.contains("value")?display(entry["value"]):"0"));
    historyTable->setItem(r,3,new QTableWidgetItem(entry.contains("relativeStrength")?display(entry["relativeStrength"]):"1"));
    historyTable->setItem(r,4,IrradiationSchedule::doseItem(selected));
}
void SolverTasks::appendInstance(QJsonObject entry) {
    int row=instanceTable->rowCount();instanceTable->insertRow(row);
    instanceTable->setItem(row,0,readonly(QString::number(entry["cell"].toInt())));
    auto *index=new QSpinBox;index->setRange(-1,1000000000);index->setSpecialValueText(uiText("全部实例"));index->setValue(entry["instance"].toInt(-1));
    instanceTable->setCellWidget(row,1,index);
    auto *volume=new QDoubleSpinBox;volume->setDecimals(8);volume->setRange(0,1.e20);volume->setSpecialValueText(uiText("按实例采样"));volume->setValue(entry["volume"].toDouble());
    instanceTable->setCellWidget(row,2,volume);
    connect(index,&QSpinBox::valueChanged,this,&SolverTasks::changed);connect(volume,&QDoubleSpinBox::valueChanged,this,&SolverTasks::changed);
}
QComboBox *SolverTasks::materialChoice(int selected,bool optional) {
    auto *combo=new QComboBox;
    if(optional)combo->addItem(uiText("系统外"),0);
    for(auto item:project["materials"].toArray()){
        auto mat=item.toObject();
        combo->addItem(QString("%1 · %2").arg(mat["id"].toInt()).arg(mat["name"].toString()),mat["id"].toInt());
    }
    int row=combo->findData(selected);
    if(row<0 && selected>0){combo->addItem(QString(uiText("材料 %1（待核对）")).arg(selected),selected);row=combo->count()-1;}
    if(row>=0)combo->setCurrentIndex(row);
    connect(combo,&QComboBox::currentIndexChanged,this,&SolverTasks::changed);
    return combo;
}
void SolverTasks::appendTransfer(QJsonObject entry) {
    int r=transferTable->rowCount();transferTable->insertRow(r);
    auto *kind=new QComboBox;kind->addItem(uiText("转移 (1/s)"),"transfer");kind->addItem(uiText("外部加料 (g/s)"),"feed");
    kind->setCurrentIndex(entry["kind"]=="feed"?1:0);transferTable->setCellWidget(r,0,kind);
    connect(kind,&QComboBox::currentIndexChanged,this,&SolverTasks::changed);
    transferTable->setCellWidget(r,1,materialChoice(entry["material"].toInt(),false));
    transferTable->setItem(r,2,new QTableWidgetItem(entry["component"].toString()));
    transferTable->setItem(r,3,new QTableWidgetItem(entry.contains("rate")?display(entry["rate"]):"0"));
    auto *target=materialChoice(entry["destination"].toInt(),true);transferTable->setCellWidget(r,4,target);
    target->setEnabled(kind->currentIndex()==0);
    connect(kind,&QComboBox::currentIndexChanged,target,[target](int i){target->setEnabled(i==0);});
}
void SolverTasks::rebuildMaterials(const QJsonObject &settings) {
    materialTable->setRowCount(0);
    auto macros=settings["macroMaterials"].toObject(),burnable=settings["burnMaterials"].toObject();
    for(auto item:project["materials"].toArray()) {
        auto mat=item.toObject();QString id=QString::number(mat["id"].toInt());
        auto macro=macros[id].toObject();int r=materialTable->rowCount();materialTable->insertRow(r);
        auto *label=readonly(id+" · "+mat["name"].toString());label->setData(Qt::UserRole,id);materialTable->setItem(r,0,label);
        auto *names=new QComboBox;names->setEditable(true);
        names->setPlaceholderText(uiText("采用材料名"));names->addItem("");
        for(auto name:settings["mgDatasets"].toArray())names->addItem(name.toString());
        names->setCurrentText(macro["dataset"].toString());materialTable->setCellWidget(r,1,names);
        connect(names,&QComboBox::currentTextChanged,this,&SolverTasks::changed);
        materialTable->setItem(r,2,new QTableWidgetItem(macro.contains("scale")?display(macro["scale"]):QString()));
        auto *on=readonly({});on->setFlags(on->flags()|Qt::ItemIsUserCheckable);
        on->setCheckState(burnable.contains(id)?Qt::Checked:Qt::Unchecked);materialTable->setItem(r,3,on);
        materialTable->setItem(r,4,new QTableWidgetItem(display(burnable.value(id))));
    }
}
void SolverTasks::setDomains(const QJsonObject &cfg) {
    project["neutronics"]=cfg.value("neutronics");
    if(cfg["materials"]==project["materials"] && cfg["geometryXml"]==project["geometryXml"] && cfg["bodies"]==project["bodies"])return;
    QSignalBlocker block(this);
    auto before=value();
    if(materialTable->rowCount()==0 && !pendingValues.isEmpty()){
        before["macroMaterials"]=pendingValues["macroMaterials"];before["burnMaterials"]=pendingValues["burnMaterials"];
    }
    project=cfg;
    instanceCells->clear();
    QSet<int> cellIds;
    auto addCell=[this,&cellIds](int id,QString name){
        if(id>0&&!cellIds.contains(id)){cellIds.insert(id);instanceCells->addItem(QString::number(id)+" · "+name,id);}
    };
    QXmlStreamReader xml(cfg["geometryXml"].toString());
    while(!xml.atEnd()){xml.readNext();if(xml.isStartElement()&&xml.name()==u"cell"){
        auto a=xml.attributes();auto mat=a.value("material").toString();
        if(!mat.isEmpty()&&mat!="void")addCell(a.value("id").toInt(),a.value("name").toString());
    }}
    for(auto b:cfg["bodies"].toArray()){auto body=b.toObject();if(body["material"].toInt()>0)addCell(body["cellId"].toInt(),body["label"].toString());}
    rebuildMaterials(before);
    transferTable->setRowCount(0);
    for(auto item:before["transfers"].toArray())appendTransfer(item.toObject());
}
QJsonObject SolverTasks::value() const {
    QJsonObject v;
    for(auto it=controls.begin();it!=controls.end();++it){
        auto *w=it.value();
        if(auto *c=qobject_cast<QCheckBox*>(w))v[it.key()]=c->isChecked();
        else if(auto *c=qobject_cast<QComboBox*>(w))v[it.key()]=c->currentData().toString();
        else if(auto *s=qobject_cast<QDoubleSpinBox*>(w))v[it.key()]=s->value();
        else if(auto *s=qobject_cast<QSpinBox*>(w))v[it.key()]=s->value();
        else if(auto *e=qobject_cast<QLineEdit*>(w))v[it.key()]=e->text().trimmed();
    }
    for(QString key:{"dimensions","lower","upper"}){
        QJsonArray vec;for(int k=0;k<3;++k)vec.append(v.take(key+QString::number(k)));v[key]=vec;
    }
    QJsonObject macros,burn;
    for(int r=0;r<materialTable->rowCount();++r){
        QString id=materialTable->item(r,0)->data(Qt::UserRole).toString();
        auto *names=qobject_cast<QComboBox*>(materialTable->cellWidget(r,1));
        auto name=names->currentText().trimmed(),scale=itemText(materialTable,r,2);
        if(!name.isEmpty()||!scale.isEmpty()) {
            QJsonObject row{{"dataset",name}};
            if(!scale.isEmpty())row["scale"]=numberText(scale);
            macros[id]=row;
        }
        if(materialTable->item(r,3)->checkState()==Qt::Checked)burn[id]=numberText(itemText(materialTable,r,4));
    }
    if(materialTable->rowCount()==0 && project["materials"].isUndefined()) {
        macros=pendingValues["macroMaterials"].toObject();burn=pendingValues["burnMaterials"].toObject();
    }
    v["macroMaterials"]=macros;v["burnMaterials"]=burn;
    v["mgDatasets"]=pendingValues["mgDatasets"].toArray();
    QJsonArray history,transfers;
    for(int r=0;r<historyTable->rowCount();++r) {
        auto *unit=qobject_cast<QComboBox*>(historyTable->cellWidget(r,1));
        history.append(QJsonObject{{"duration",numberText(itemText(historyTable,r,0))},{"unit",unit->currentText()},
            {"value",numberText(itemText(historyTable,r,2))},{"relativeStrength",numberText(itemText(historyTable,r,3))},
            {"doseAtEnd",historyTable->item(r,4)->checkState()==Qt::Checked}});
    }
    for(int r=0;r<transferTable->rowCount();++r){
        auto current=[this,r](int col){return qobject_cast<QComboBox*>(transferTable->cellWidget(r,col))->currentData();};
        transfers.append(QJsonObject{{"kind",current(0).toString()},{"material",current(1).toInt()},{"destination",current(4).toInt()},
            {"component",itemText(transferTable,r,2)},{"rate",numberText(itemText(transferTable,r,3))}});
    }
    QJsonArray instances;
    for(int r=0;r<instanceTable->rowCount();++r)
        instances.append(QJsonObject{{"cell",itemText(instanceTable,r,0).toInt()},
            {"instance",qobject_cast<QSpinBox*>(instanceTable->cellWidget(r,1))->value()},
            {"volume",qobject_cast<QDoubleSpinBox*>(instanceTable->cellWidget(r,2))->value()}});
    v["instanceRows"]=instances;v["history"]=history;v["transfers"]=transfers;return v;
}
void SolverTasks::setControls(const QJsonObject &settings) {
    QJsonObject v=settings;
    for(QString key:{"dimensions","lower","upper"}){
        auto a=v[key].toArray();for(int k=0;k<a.size()&&k<3;++k)v[key+QString::number(k)]=a[k];
    }
    for(auto it=controls.begin();it!=controls.end();++it) {
        const auto v0=v.value(it.key());if(v0.isUndefined())continue;auto *w=it.value();
        if(auto *c=qobject_cast<QCheckBox*>(w))c->setChecked(v0.toBool());
        else if(auto *c=qobject_cast<QComboBox*>(w)){auto i=c->findData(v0.toString());if(i>=0)c->setCurrentIndex(i);}
        else if(auto *s=qobject_cast<QDoubleSpinBox*>(w))s->setValue(v0.toDouble());
        else if(auto *s=qobject_cast<QSpinBox*>(w))s->setValue(v0.toInt());
        else if(auto *e=qobject_cast<QLineEdit*>(w))e->setText(v0.toString());
    }
}
void SolverTasks::setValue(const QJsonObject &input) {
    QSignalBlocker block(this);
    auto settings=defaults;
    for(auto it=input.begin();it!=input.end();++it)settings[it.key()]=it.value();
    pendingValues=settings;setControls(settings);rebuildMaterials(settings);
    historyTable->setRowCount(0);
    const auto history=settings["history"].toArray();
    const auto selected=IrradiationSchedule::doseSteps(history,project["neutronics"].toObject()["photonTimeIndices"].toArray());
    for(int i=0;i<history.size();++i)appendStep(history[i].toObject(),selected.contains(i+1));
    transferTable->setRowCount(0);
    for(auto item:settings["transfers"].toArray())appendTransfer(item.toObject());
    instanceTable->setRowCount(0);
    for(auto item:settings["instanceRows"].toArray())appendInstance(item.toObject());
}
void SolverTasks::showResults(const QString &folder) {
    if(folder.isEmpty()){
        resultFolder.clear();report={};metrics->setRowCount(0);files->clear();useResult->setEnabled(false);viewD1s->hide();return;
    }
    QFile f(QDir(folder).filePath("solver-results.json"));
    if(!f.open(QIODevice::ReadOnly))return;
    resultFolder=folder;report=QJsonDocument::fromJson(f.readAll()).object();
    viewD1s->setVisible(report["task"]=="solver-d1s" && QFileInfo(QDir(folder).filePath("d1s-responses.csv")).isFile());
    metrics->setRowCount(0);
    for(auto v:report["metrics"].toArray()){
        auto e=v.toObject();int r=metrics->rowCount();metrics->insertRow(r);
        metrics->setItem(r,0,readonly(e["name"].toString()));metrics->setItem(r,1,readonly(display(e["value"])));
        metrics->setItem(r,2,readonly(e["unit"].toString()));
    }
    files->clear();
    for(auto p:report["artifacts"].toArray())files->addItem(p.toString());
    bool inspected=report["task"]=="solver-inspect-mg";
    useResult->setText(inspected?uiText("使用此库并选择材料数据集"):uiText("将本次 MGXS 应用到当前工程"));
    useResult->setEnabled(inspected || (report["task"]=="solver-mgxs" && QFileInfo::exists(QDir(folder).filePath("mgxs.h5"))));
    pages->setCurrentIndex(pages->count()-1);
}
