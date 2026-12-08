#include "StudioLanguage.h"
#include "DataTools.h"
DataTools::DataTools(QWidget* parent):QWidget(parent){
    auto layout=new QVBoxLayout(this);
    auto pages=new QTabWidget;
    layout->addWidget(pages);
    auto lib=new QWidget;
    auto form=new QFormLayout(lib);
    pages->addTab(lib,uiText("核数据库"));
    format=new QComboBox;
    for(const auto& pair:QList<QPair<QString,QString>>{{uiText("已有 OpenMC HDF5"),"hdf5"},{uiText("中子 ACE"),"ace-neutron"},{uiText("光子 ACE"),"ace-photon"},{uiText("热散射 ACE"),"ace-thermal"},{uiText("中子 ENDF（NJOY）"),"endf-neutron"},{uiText("热散射 ENDF（NJOY）"),"endf-thermal"},{uiText("光子 ENDF"),"endf-photon"}})
        format->addItem(pair.first,pair.second);
    form->addRow(uiText("输入格式"),format);
    temperature=new QDoubleSpinBox;
    temperature->setRange(0.1,100000);temperature->setDecimals(2);temperature->setValue(293.6);
    form->addRow(uiText("处理温度 K"),temperature);
    temperature->setEnabled(false);
    auto companionRow=new QWidget;auto crow=new QHBoxLayout(companionRow);crow->setContentsMargins(0,0,0,0);
    auto companionLabel=new QLabel;companion=new QLineEdit;auto browseCompanion=new QPushButton(uiText("选择…"));crow->addWidget(companion);crow->addWidget(browseCompanion);
    form->addRow(companionLabel,companionRow);form->setRowVisible(companionRow,false);
    connect(browseCompanion,&QPushButton::clicked,this,[this]{auto p=QFileDialog::getOpenFileName(this,uiText("选择配套评价文件"));if(!p.isEmpty())companion->setText(p);});
    connect(companion,&QLineEdit::textChanged,this,&DataTools::changed);
    connect(format,&QComboBox::currentIndexChanged,this,[this,form,companionRow,companionLabel]{auto kind=format->currentData().toString();
        temperature->setEnabled(kind=="endf-neutron"||kind=="endf-thermal");
        form->setRowVisible(companionRow,kind=="endf-photon"||kind=="endf-thermal");
        companionLabel->setText(kind=="endf-thermal"?uiText("配套中子 ENDF"):uiText("原子弛豫 ENDF（可选）"));emit changed();});
    connect(temperature,&QDoubleSpinBox::valueChanged,this,&DataTools::changed);
    files=new QListWidget;
    files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form->addRow(uiText("数据文件"),files);
    auto buttons=new QHBoxLayout;
    auto add=new QPushButton(uiText("选择文件…"));auto remove=new QPushButton(uiText("移除所选"));buttons->addWidget(add);buttons->addWidget(remove);form->addRow(buttons);
    connect(add,&QPushButton::clicked,this,[this]{for(auto path:QFileDialog::getOpenFileNames(this,uiText("选择核数据文件")))if(files->findItems(path,Qt::MatchExactly).isEmpty())files->addItem(path);emit changed();});
    connect(remove,&QPushButton::clicked,this,[this]{for(auto item:files->selectedItems())delete item;emit changed();});
    auto generate=new QPushButton(uiText("生成截面库索引"));generate->setObjectName("dataCreateIndex");form->addRow(generate);
    connect(generate,&QPushButton::clicked,this,[this]{emit taskRequested("data-library");});
    applyIndex=new QPushButton(uiText("将生成的索引用于当前工程"));form->addRow(applyIndex);applyIndex->setEnabled(false);
    connect(applyIndex,&QPushButton::clicked,this,[this]{emit libraryRequested(generatedIndex);});
    auto debug=new QWidget;auto df=new QFormLayout(debug);pages->addTab(debug,uiText("丢粒子与重叠"));
    auto picker=[this,df](QString title,QString filter){
        auto row=new QHBoxLayout;auto field=new QLineEdit;auto button=new QPushButton(uiText("选择…"));row->addWidget(field,1);row->addWidget(button);
        df->addRow(title,row);connect(button,&QPushButton::clicked,this,[this,field,filter,title]{auto p=QFileDialog::getOpenFileName(this,title,{},filter);if(!p.isEmpty())field->setText(p);});
        connect(field,&QLineEdit::textChanged,this,&DataTools::changed);return field;
    };
    logFile=picker(uiText("运行日志"),uiText("日志 (*.log *.out *.txt);;所有文件 (*)"));
    restartFile=picker(uiText("粒子重启文件"),"HDF5 (*.h5 *.hdf5)");
    auto inspect=new QPushButton(uiText("读取诊断记录"));df->addRow(inspect);connect(inspect,&QPushButton::clicked,this,[this]{emit taskRequested("data-lost");});
    results=new QTreeWidget;results->setHeaderLabels({uiText("结果"),uiText("内容")});results->setColumnWidth(0,115);layout->addWidget(results,1);
    locate=new QPushButton(uiText("在当前几何中定位所选栅元"));layout->addWidget(locate);locate->setEnabled(false);
    markPoint=new QPushButton(uiText("在视窗标出粒子重启初始位置"));layout->addWidget(markPoint);
    markPoint->setObjectName("markRestartPosition");markPoint->setCheckable(true);markPoint->setEnabled(false);
    connect(results,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item){
        markPoint->setChecked(false);
        markPoint->setEnabled(item&&item->data(0,Qt::UserRole+1).isValid());
    });
    connect(markPoint,&QPushButton::toggled,this,[this](bool checked){
        auto row=results->currentItem();
        emit diagnosticPointRequested(checked&&row?row->data(0,Qt::UserRole+1).toJsonArray():QJsonArray{});
    });
    connect(results,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item){locate->setEnabled(item&&item->data(0,Qt::UserRole).isValid());});
    connect(locate,&QPushButton::clicked,this,[this]{if(auto item=results->currentItem())emit cellRequested(item->data(0,Qt::UserRole).toInt());});
}
QJsonObject DataTools::value()const{
    QJsonArray list;for(int i=0;i<files->count();++i)list.append(files->item(i)->text());
    return {{"format",format->currentData().toString()},{"files",list},{"companion",companion->text()},{"temperatureK",temperature->value()},{"logFile",logFile->text()},{"restartFile",restartFile->text()}};
}
void DataTools::setValue(const QJsonObject& cfg){
    QSignalBlocker block(this);format->setCurrentIndex(qMax(0,format->findData(cfg["format"].toString())));
    companion->setText(cfg["companion"].toString());files->clear();for(auto f:cfg["files"].toArray())files->addItem(f.toString());
    temperature->setValue(cfg["temperatureK"].toDouble(293.6));logFile->setText(cfg["logFile"].toString());restartFile->setText(cfg["restartFile"].toString());
}
void DataTools::showResults(const QString& folder){
    results->clear();generatedIndex.clear();applyIndex->setEnabled(false);locate->setEnabled(false);
    if(folder.isEmpty())return;
    QFile file(QDir(folder).filePath("data-results.json"));if(!file.open(QIODevice::ReadOnly))return;
    auto obj=QJsonDocument::fromJson(file.readAll()).object();
    if(obj.contains("index")){generatedIndex=QDir(folder).filePath(obj["index"].toString());applyIndex->setEnabled(QFileInfo::exists(generatedIndex));}
    for(auto v:obj["entries"].toArray()){auto e=v.toObject();new QTreeWidgetItem(results,{e["type"].toString(),e["materials"].toVariant().toStringList().join(", ")});}
    for(auto v:obj["findings"].toArray()){
        auto e=v.toObject();auto item=new QTreeWidgetItem(results,{e["kind"].toString(),e["text"].toString()});
        if(e["xyz"].toArray().size()==3){auto xyz=e["xyz"].toArray();QStringList pos;for(auto n:xyz)pos<<QString::number(n.toDouble());item->setText(1,"("+pos.join(", ")+") cm");item->setData(0,Qt::UserRole+1,xyz);}
        for(auto id:e["cells"].toArray()){auto cell=new QTreeWidgetItem(item,{uiText("栅元"),QString::number(id.toInt())});cell->setData(0,Qt::UserRole,id.toInt());}
        if(e["surface"].isDouble()){
            auto surface=new QTreeWidgetItem(item,{uiText("曲面"),QString::number(e["surface"].toInt())});
            for(auto id:e["surfaceCells"].toArray()){
                auto cell=new QTreeWidgetItem(surface,{uiText("引用此面的栅元"),QString::number(id.toInt())});
                cell->setData(0,Qt::UserRole,id.toInt());
            }
            surface->setExpanded(true);
        }
        item->setExpanded(true);
    }
    if(!results->topLevelItemCount())new QTreeWidgetItem(results,{uiText("日志"),uiText("未找到丢粒子或重叠记录")});
}
