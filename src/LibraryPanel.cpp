#include "StudioLanguage.h"
#include "LibraryPanel.h"
#include "DefinitionInfo.h"
#include "XmlImport.h"
#include "ConfigEditors.h"
#include "ModelEditors.h"
#include "SourceConfig.h"
#include "StudioAppearance.h"
namespace {
QJsonObject templateForDisplay(QJsonObject value) {
 for(const auto* field:{"name","category","description"}){
  if(value.contains(field))value[field]=StudioLanguage::catalogText(value[field].toString());
 }
 return value;
}
int indexOf(QTreeWidget* tree){auto i=tree->currentItem();return i&&i->data(0,Qt::UserRole).isValid()?i->data(0,Qt::UserRole).toInt():-1;}
void choose(QTreeWidget* tree,int index){QTreeWidgetItemIterator it(tree);while(*it){auto i=*it;if(i->data(0,Qt::UserRole).isValid()&&i->data(0,Qt::UserRole).toInt()==index){tree->setCurrentItem(i);return;}++it;}}
void populate(QTreeWidget* tree,const QJsonArray& values,const QString& kind,bool templates){
 tree->clear();
 const bool material=kind=="materials",source=kind=="sources";
 const bool table=material||source;
 QMap<QString,QTreeWidgetItem*> groups;
 for(int index=0;index<values.size();++index){
  const auto original=values.at(index).toObject();
  const auto value=templates?templateForDisplay(original):original;
  auto parent=tree->invisibleRootItem();
  QString category;
  if(templates||!table){
   category=StudioAppearance::category(original,material);
   auto& group=groups[category];
   if(!group){
    group=new QTreeWidgetItem(tree,{StudioLanguage::catalogText(category)});
    group->setIcon(0,StudioAppearance::icon("assembly"));
    group->setExpanded(true);
   }
   parent=group;
  }
  auto item=new QTreeWidgetItem(parent);
  const int id=value["id"].toInt();
  QString name=value["name"].toString();
  const QString description=value["description"].toString();
  if(source&&name.isEmpty()){
   name=description;
   if(name.isEmpty())name=QFileInfo(value["filename"].toString()).fileName();
   if(name.isEmpty())name=value.contains("xml")?uiText("XML 粒子源"):uiText("粒子源");
  }
  if(table&&templates){
   item->setText(0,name);
   item->setText(1,description);
  }else if(table){
   const QString prefix=material?"M":"S";
   item->setText(0,source&&id<=0?QStringLiteral("—"):prefix+QString::number(id));
   item->setText(1,name.isEmpty()?description:name);
  }else{
   item->setText(0,templates?name:QString("%1 · %2").arg(id).arg(name));
  }
  item->setData(0,Qt::UserRole,index);
  for(int col=0;col<tree->columnCount();++col)item->setToolTip(col,description.isEmpty()?name:description);
  const QString icon=material?"swatch":source?"source":category=="网格类"?"mesh":"body";
  item->setIcon(0,StudioAppearance::icon(icon,StudioAppearance::materialColor(templates?index+1:id)));
 }
}

QTreeWidget* tree(const QString& kind,bool templates){
 auto view=new QTreeWidget;
 view->setUniformRowHeights(true);
 if(kind!="sources"&&kind!="materials"){
  view->setHeaderHidden(true);
  view->setIconSize(QSize(22,22));
  view->setStyleSheet("QTreeView::item{height:29px}QTreeView::item:selected{background:#d5e7f7;color:#18374e}");
  return view;
 }
 const QString noun=kind=="sources"?uiText("源"):(StudioLanguage::english()?"Material":uiText("材料"));
 const QString prefix=noun+(StudioLanguage::english()?" ":"");
 view->setIconSize(QSize(14,14));
 view->setIndentation(16);
 view->setStyleSheet("QTreeView::item{height:22px}QTreeView::item:selected{background:#d5e7f7;color:#18374e}");
 view->setAllColumnsShowFocus(true);
 view->setRootIsDecorated(templates);
 if(templates){
  view->setHeaderLabels({prefix+uiText("名称"),uiText("说明")});
  view->setColumnWidth(0,175);
 }else{
  view->setHeaderLabels({prefix+uiText("编号"),prefix+uiText("名称 / 说明")});
  view->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
  view->setAlternatingRowColors(true);
 }
 return view;
}
}
LibraryPanel::LibraryPanel(QString kind,QString path,QWidget* parent):QWidget(parent),kind(kind){
 setObjectName(kind+"Panel");QFile f(path);if(f.open(QIODevice::ReadOnly))catalog=QJsonDocument::fromJson(f.readAll()).array();
 auto layout=new QVBoxLayout(this);auto filter=new QLineEdit;filter->setPlaceholderText(uiText("搜索内置库名称、用途…"));layout->addWidget(filter);
 layout->addWidget(new QLabel(kind=="sources"?uiText("粒子源示例库（官方用法适配，加入后可编辑）"):kind=="materials"?uiText("内置材料库（独立模板，选择后查看详情）"):uiText("Tally 模板库（添加后才进入当前工程）")));libraryList=tree(kind,true);libraryList->setMaximumHeight(210);layout->addWidget(libraryList);populate(libraryList,catalog,kind,true);
 libraryList->setObjectName(kind+"LibraryList");
 connect(filter,&QLineEdit::textChanged,this,[this](QString s){for(int i=0;i<libraryList->topLevelItemCount();++i){auto group=libraryList->topLevelItem(i);bool visible=false;for(int k=0;k<group->childCount();++k){auto item=group->child(k);bool match=(item->text(0)+item->toolTip(0)+group->text(0)).contains(s,Qt::CaseInsensitive);item->setHidden(!match);visible|=match;}group->setHidden(!visible);}});
 connect(libraryList,&QTreeWidget::currentItemChanged,this,[this]{int row=indexOf(libraryList);if(row>=0)showDetails(templateForDisplay(catalog[row].toObject()));});
 if(kind=="materials"){auto create=new QPushButton(uiText("自定义材料…"));create->setObjectName("materialsCreateButton");layout->addWidget(create);connect(create,&QPushButton::clicked,this,&LibraryPanel::createMaterial);}
 auto add=new QPushButton(uiText("↓ 从库加入当前工程"));layout->addWidget(add);connect(add,&QPushButton::clicked,this,[this]{addTemplate(indexOf(libraryList));});
 layout->addWidget(new QLabel(kind=="sources"?uiText("当前工程粒子源列表（共同采样，按strength加权）"):kind=="materials"?uiText("当前工程材料列表"):uiText("当前工程 Tally 列表")));usedList=tree(kind,false);usedList->setObjectName(kind+"UsedList");usedList->setContextMenuPolicy(Qt::CustomContextMenu);layout->addWidget(usedList);
 connect(usedList,&QTreeWidget::currentItemChanged,this,[this]{int row=indexOf(usedList);if(row>=0)showDetails(used[row].toObject());});
 connect(usedList,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem* item,int){if(!item||!item->data(0,Qt::UserRole).isValid())return;usedList->setCurrentItem(item);edit();});
 for(auto tree:{usedList,libraryList})connect(tree,&QTreeWidget::itemClicked,this,[this,tree]{
  const int row=indexOf(tree);const auto& values=tree==usedList?used:catalog;
  if(row>=0){auto value=values.at(row).toObject();if(tree==libraryList)value=templateForDisplay(value);if(value==displayed)emit selected(value);else showDetails(value);}
 });
 auto row=new QHBoxLayout;auto load=new QPushButton(uiText("加载文件…"));auto clearButton=new QPushButton(uiText("清空列表"));auto editButton=new QPushButton(uiText("查看 / 编辑"));row->addWidget(load);row->addWidget(clearButton);row->addWidget(editButton);layout->addLayout(row);
 connect(load,&QPushButton::clicked,this,[this]{auto p=QFileDialog::getOpenFileName(this,uiText("加载到当前工程"),{},this->kind=="sources"?uiText("OpenMC源文件 (*.xml *.json *.h5 *.hdf5)"):"OpenMC XML / JSON (*.xml *.json)");if(p.isEmpty())return;try{importFile(p);}catch(const std::exception& e){QMessageBox::warning(this,uiText("加载失败"),QString::fromUtf8(e.what()));}});
 if(kind=="materials"){
 auto recipe=new QPushButton(uiText("混合材料 / NCrystal…"));layout->addWidget(recipe);
 connect(recipe,&QPushButton::clicked,this,[this]{int id=1;for(auto m:used)id=qMax(id,m.toObject()["id"].toInt()+1);QJsonObject value{{"id",id},{"name",uiText("混合材料")}};if(editMaterialRecipe(this,used,value))merge({value});});}
 if(kind=="sources"){auto create=new QPushButton(uiText("自由定义源…"));layout->addWidget(create);connect(create,&QPushButton::clicked,this,[this]{int id=1;QSet<int> ids;for(auto v:used)ids.insert(v.toObject()["id"].toInt());while(ids.contains(id))++id;QJsonObject o{{"id",id},{"name",uiText("自由定义源")}};if(editSourceConfig(this,o)){used.append(o);refresh(used.size()-1);emit changed();}});}connect(clearButton,&QPushButton::clicked,this,&LibraryPanel::clear);connect(editButton,&QPushButton::clicked,this,&LibraryPanel::edit);
 connect(usedList,&QTreeWidget::customContextMenuRequested,this,[this](QPoint p){auto item=usedList->itemAt(p);if(!item||!item->data(0,Qt::UserRole).isValid())return;usedList->setCurrentItem(item);QMenu menu;auto edit=menu.addAction(uiText("查看 / 编辑"));auto remove=menu.addAction(uiText("删除此项"));auto chosen=menu.exec(usedList->viewport()->mapToGlobal(p));if(chosen==remove)removeSelected();else if(chosen==edit)this->edit();});
 details=new QPlainTextEdit;details->setReadOnly(true);details->setMaximumHeight(200);layout->addWidget(details);
}
void LibraryPanel::showDetails(QJsonObject o){
 displayed=o;
 const auto infoKind=kind=="sources"?DefinitionInfo::Kind::Source:kind=="materials"?DefinitionInfo::Kind::Material:DefinitionInfo::Kind::Tally;
 details->setPlainText(DefinitionInfo::summary(infoKind,o));
 emit selected(o);
}
void LibraryPanel::refresh(int index){
 if(index<0)index=indexOf(usedList);
 QSignalBlocker b(usedList);populate(usedList,used,kind,false);
 if(used.isEmpty()){showDetails({});return;}
 index=qBound(0,index,int(used.size())-1);choose(usedList,index);showDetails(used.at(index).toObject());
}
void LibraryPanel::setItems(QJsonArray values){used=values;refresh(0);}
void LibraryPanel::addTemplate(int index){if(index<0||index>=catalog.size())return;auto o=catalog[index].toObject();o["name"]=StudioLanguage::catalogText(o["name"].toString());int id=1;QSet<int> ids;for(auto v:used)ids.insert(v.toObject()["id"].toInt());while(ids.contains(id))++id;o["id"]=id;o.remove("description");used.append(o);refresh(used.size()-1);emit changed();}
void LibraryPanel::merge(QJsonArray values){
 QSet<int> ids;for(auto v:used)ids.insert(v.toObject()["id"].toInt());QSet<int> incoming;
 for(auto v:values){auto o=v.toObject();int id=o["id"].toInt();if(id<=0||ids.contains(id)||incoming.contains(id))throw std::runtime_error(QString(uiText("编号 %1 重复；请先删除冲突项或清空当前列表后加载，保留 XML 引用编号。")).arg(id).toStdString());incoming.insert(id);}
 for(auto v:values)used.append(v);refresh();emit changed();
}
void LibraryPanel::removeSelected(){int r=indexOf(usedList);if(r<0)return;used.removeAt(r);refresh();emit changed();}
void LibraryPanel::clear(){used={};refresh();emit changed();}
void LibraryPanel::importFile(const QString& path){QJsonArray a;if(kind=="sources"){a=importSourceConfig(path);QSet<int> ids;for(auto v:used)ids.insert(v.toObject()["id"].toInt());for(int i=0;i<a.size();++i){auto o=a[i].toObject();int id=1;while(ids.contains(id))++id;ids.insert(id);o["id"]=id;a[i]=o;}merge(a);return;}if(QFileInfo(path).suffix().compare("xml",Qt::CaseInsensitive)==0){auto o=XmlImport::read(path);if(!o.contains(kind))throw std::runtime_error(uiText("XML 中没有对应的材料 / tally 节点"));a=o[kind].toArray();}else{QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("无法读取文件"));QJsonParseError e;auto doc=QJsonDocument::fromJson(f.readAll(),&e);if(e.error!=QJsonParseError::NoError)throw std::runtime_error(uiText("JSON 格式错误"));a=doc.isArray()?doc.array():doc.object()[kind].toArray();if(a.isEmpty())throw std::runtime_error(uiText("没有可加载的项目"));}merge(a);}
void LibraryPanel::selectItem(int row){
 if(row<0||row>=used.size())return;
 choose(usedList,row);
 const auto value=used.at(row).toObject();
 if(value!=displayed)showDetails(value);
}
void LibraryPanel::editItem(int row){if(row>=0&&row<used.size()){selectItem(row);edit();}}
void LibraryPanel::edit(){
 int row=indexOf(usedList);if(row<0)return;auto value=used[row].toObject();
 if(!(kind=="sources"?editSourceConfig(this,value):kind=="materials"?((value.contains("mixture")||value.contains("ncrystal"))?editMaterialRecipe(this,used,value):editMaterialConfig(this,value)):editTallyConfig(this,value)))return;
 for(int i=0;i<used.size();++i)if(i!=row&&used[i].toObject()["id"]==value["id"]){QMessageBox::warning(this,uiText("编号冲突"),uiText("当前工程已有此ID，修改未应用"));return;}
 used[row]=value;refresh(row);emit changed();
}

void LibraryPanel::createMaterial(){
 int id=1;QSet<int> ids;for(auto v:used)ids.insert(v.toObject()["id"].toInt());while(ids.contains(id))++id;
 QJsonObject value{{"id",id},{"name",uiText("自定义材料")},{"density",1.0},{"densityUnits","g/cm3"},{"fractionType","ao"},{"nuclides",QJsonArray{}}};
 if(!editMaterialConfig(this,value))return;
 if(ids.contains(value["id"].toInt())){QMessageBox::warning(this,uiText("编号冲突"),uiText("当前工程已有此材料ID，材料未添加"));return;}
 used.append(value);refresh(used.size()-1);emit changed();
}
