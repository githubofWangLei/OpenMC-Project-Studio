#include "StudioLanguage.h"
#include "MainWindow.h"
#include "StudioAppearance.h"
#include "DefinitionInfo.h"
#include <QtXml>
namespace {
QStringList itemBodies(QTreeWidgetItem* item){QStringList ids;if(!item)return ids;auto id=item->data(0,Qt::UserRole).toString();if(id=="world")return {"world"};if(!id.isEmpty())ids<<id;for(int i=0;i<item->childCount();++i)ids<<itemBodies(item->child(i));return ids;}
QString arrayText(QJsonArray a,QString delimiter=", "){QStringList s;for(auto v:a)s<<v.toVariant().toString();return s.join(delimiter);}
QString materialLabel(int id,const QHash<int,QString>& names){
 return QString(uiText("材料 M%1（%2）")).arg(id).arg(id==0?QString(uiText("真空")):names.value(id,uiText("未加载")));
}
QString materialField(const QDomElement& cell){
 return cell.attribute("material",cell.firstChildElement("material").text()).simplified();
}
bool singleMaterial(const QDomElement& cell){
 bool numeric=false;auto text=materialField(cell);text.toInt(&numeric);
 return !cell.hasAttribute("fill")&&cell.firstChildElement("fill").isNull()&&(text.isEmpty()||text=="void"||numeric);
}
void setCellMaterial(QDomElement cell,int material){
 cell.setAttribute("material",material?QString::number(material):QString("void"));
 while(!cell.firstChildElement("material").isNull())cell.removeChild(cell.firstChildElement("material"));
}

}
void MainWindow::refreshGeometryTree(){
 if(!geometryTree||updatingGeometryTree)return;updatingGeometryTree=true;QSignalBlocker guard(geometryTree);QSet<QString> expanded,known;std::function<void(QTreeWidgetItem*)> save=[&](QTreeWidgetItem* i){known.insert(i->data(0,Qt::UserRole+2).toString());if(i->isExpanded())expanded.insert(i->data(0,Qt::UserRole+2).toString());for(int k=0;k<i->childCount();++k)save(i->child(k));};if(geometryTree->topLevelItemCount())save(geometryTree->topLevelItem(0));auto selected=cad->selectedIds();geometryTree->clear();auto world=new QTreeWidgetItem(geometryTree);world->setText(0,uiText("世界 World"));world->setIcon(0,StudioAppearance::icon("world"));world->setData(0,Qt::UserRole,"world");world->setData(0,Qt::UserRole+2,"world");world->setFlags(world->flags()|Qt::ItemIsUserCheckable);world->setCheckState(0,cad->isWorldVisible()?Qt::Checked:Qt::Unchecked);world->setSelected(selected.contains("world"));world->setExpanded(true);if(actions.contains("worldFrame")){QSignalBlocker blocker(actions["worldFrame"]);actions["worldFrame"]->setChecked(cad->isWorldVisible());}auto bounds=cad->worldBounds();world->setToolTip(0,QString(uiText("显示世界：%1 × %2 × %3 mm；仅在越界时扩展。此复选框仅控制世界框，不联动内部实体")).arg(bounds[3].toDouble()-bounds[0].toDouble()).arg(bounds[4].toDouble()-bounds[1].toDouble()).arg(bounds[5].toDouble()-bounds[2].toDouble()));
 QHash<int,QString> names;for(auto v:materialPanel->items()){auto m=v.toObject();names.insert(m["id"].toInt(),m["name"].toString());}
 const bool byMaterial=geometryGrouping->currentIndex()==1;geometryTree->setColumnHidden(1,byMaterial);geometryTree->setColumnHidden(2,byMaterial);
 if(sourceData.contains("rawGeometryIndex")&&cad->scene().isEmpty()){
 auto index=sourceData["rawGeometryIndex"].toObject();auto display=cad->csgDisplayData();QSet<int> sampled;for(auto group:display["groups"].toArray())sampled.insert(group.toObject()["cellId"].toInt());auto hidden=display["hiddenCells"].toArray();bool materialMode=geometryGrouping->currentIndex()==1;QMap<QString,QTreeWidgetItem*> groups;
 const auto cells=index["cells"].toArray();int listed=0;
 for(auto value:cells){

  auto cell=value.toObject();auto u=cell["universe"].toString("0"),mat=cell["material"].toString("void"),id="CSG_"+cell["id"].toString();auto key=materialMode?mat:u;QString title="Universe "+u;
  bool filled=cell.contains("fill");bool single=false;int number=mat.toInt(&single);
  if(materialMode){
   if(filled){key="fill/"+cell["fill"].toString();title=uiText("填充 U")+cell["fill"].toString();}
   else if(mat=="void"||mat.isEmpty()||single)title=materialLabel(number,names);
   else title=uiText("分布材料 ")+mat;
  }
  if(!groups.contains(key)){
   auto group=new QTreeWidgetItem(world,{title});groups[key]=group;
   group->setIcon(0,materialMode&&!filled?StudioAppearance::icon("swatch",StudioAppearance::materialColor(number)):StudioAppearance::icon("assembly"));
   auto path=(materialMode?"mat/":"universe/")+key;group->setData(0,Qt::UserRole+2,path);
   group->setExpanded(known.contains(path)?expanded.contains(path):materialMode);
  }
  auto label=uiText("栅元 ")+cell["id"].toString();if(!cell["name"].toString().isEmpty())label+=" · "+cell["name"].toString();
  auto item=new QTreeWidgetItem(groups[key],{label,cell["id"].toString(),filled?"U"+cell["fill"].toString():mat=="void"?"M0":"M"+mat});
  item->setData(0,Qt::UserRole,id);item->setData(0,Qt::UserRole+4,cell["xml"].toString());
  if(!materialMode)item->setIcon(0,StudioAppearance::icon("swatch",StudioAppearance::materialColor(number)));item->setSelected(selected.contains(id));
  if(sampled.contains(cell["id"].toString().toInt())){item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(0,hidden.contains(id)?Qt::Unchecked:Qt::Checked);item->setToolTip(0,uiText("CSG曲面显示；同编号实例一起选择。原始XML完整保留；不作为CAD或干涉认证。"));}else item->setToolTip(0,uiText("定义完整保留；此栅元为空区/容器，或其实例为空区/尚未完成重建；详见重建报告。"));
  if(openProgress)openProgress(uiText("建立栅元树"),++listed,cells.size());
 }
 for(auto group:groups){
  int checked=0,visibleRows=0;
  for(int i=0;i<group->childCount();++i){auto child=group->child(i);if(child->data(0,Qt::CheckStateRole).isValid()){++visibleRows;checked+=child->checkState(0)==Qt::Checked;}}
  if(visibleRows)group->setCheckState(0,checked==0?Qt::Unchecked:checked==visibleRows?Qt::Checked:Qt::PartiallyChecked);
 }
 auto surfaceRoot=new QTreeWidgetItem(world,{uiText("全部曲面（原始定义）")});const auto surfaces=index["surfaces"].toArray();listed=0;for(auto value:surfaces){auto surface=value.toObject();auto item=new QTreeWidgetItem(surfaceRoot,{surface["type"].toString(),surface["id"].toString()});item->setData(0,Qt::UserRole+4,surface["xml"].toString());if(openProgress)openProgress(uiText("建立曲面索引"),++listed,surfaces.size());}world->setExpanded(true);cad->colorByMaterial(materialMode);updatingGeometryTree=false;return;
 }
 QMap<QString,QTreeWidgetItem*> groups;groups["world"]=world;bool materialMode=geometryGrouping->currentIndex()==1;auto rows=snapshot["bodies"].toArray();
 QMap<QString,QTreeWidgetItem*> sourceNodes;QMap<QString,int> nodeBodyCounts;QSet<QString> liveIds;for(auto row:rows){auto body=row.toObject();liveIds.insert(body["id"].toString());nodeBodyCounts[body["assemblyNode"].toString()]++;}
 if(!materialMode)for(auto value:snapshot["cadAssembly"].toArray()){
  auto node=value.toObject();auto id=node["id"].toString(),parentId=node["parent"].toString();if(id.isEmpty())continue;
  if(node["kind"]=="part"&&!node["bodyIds"].toArray().isEmpty()&&nodeBodyCounts.value(id)==0)continue;
  auto parent=parentId.isEmpty()?world:sourceNodes.value(parentId,world);auto item=new QTreeWidgetItem(parent);item->setText(0,node["name"].toString());item->setIcon(0,StudioAppearance::icon(node["kind"]=="assembly"?"assembly":"body"));item->setData(0,Qt::UserRole+2,id);item->setData(0,Qt::UserRole+5,node);item->setToolTip(0,uiText("原始STEP节点：")+node["name"].toString()+uiText("\n实例：")+node["occurrenceLabel"].toString()+uiText("\n定义：")+node["definitionLabel"].toString());item->setExpanded(known.contains(id)?expanded.contains(id):parent==world);sourceNodes[id]=item;
  if(node["empty"].toBool()){item->setText(2,uiText("空节点"));item->setForeground(0,QColor("#7a8794"));}else{item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(0,Qt::Checked);}
 }
 for(int row=0;row<rows.size();++row){auto b=rows[row].toObject();int mat=b["material"].toInt();QColor color=materialMode?StudioAppearance::materialColor(mat):QColor(b["displayColor"].toString(b["cadColor"].toString("#7da9c7")));QTreeWidgetItem* parent=world;QString path="world";QStringList labels,keys;QTreeWidgetItem* preservedLeaf=nullptr;
  auto sourceNode=b["assemblyNode"].toString();if(!materialMode&&sourceNodes.contains(sourceNode)){if(nodeBodyCounts.value(sourceNode)==1)preservedLeaf=sourceNodes[sourceNode];else parent=sourceNodes[sourceNode];}
  if(materialMode){labels<<materialLabel(mat,names);keys<<"material/"+QString::number(mat);}else if(!sourceNodes.contains(sourceNode)){for(auto v:b["assemblyPath"].toArray())labels<<v.toString();for(auto v:b["assemblyKeys"].toArray())keys<<v.toString();if(labels.isEmpty()){labels<<b["source"].toString(uiText("原生建模"));keys<<b["importId"].toString("native");}}
  for(int i=0;i<labels.size();++i){path+="/"+keys.value(i,labels[i]);if(!groups.contains(path)){auto item=new QTreeWidgetItem(parent);item->setText(0,labels[i]);item->setIcon(0,StudioAppearance::icon(materialMode?"swatch":"assembly",materialMode?StudioAppearance::materialColor(mat):QColor()));item->setData(0,Qt::UserRole+2,path);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(0,Qt::Checked);item->setExpanded(!known.contains(path)||expanded.contains(path));groups[path]=item;}parent=groups[path];}
  auto item=preservedLeaf?preservedLeaf:new QTreeWidgetItem(parent);item->setText(0,materialMode?QString(uiText("栅元 %1 · %2")).arg(b["cellId"].toInt()).arg(b["label"].toString()):preservedLeaf?b["productName"].toString(b["label"].toString()):b["label"].toString());item->setText(1,QString::number(b["cellId"].toInt()));item->setText(2,"M"+QString::number(mat));if(!materialMode)item->setIcon(0,StudioAppearance::icon("swatch",color));item->setIcon(2,StudioAppearance::icon("swatch",StudioAppearance::materialColor(mat)));item->setData(0,Qt::UserRole,b["id"].toString());if(!preservedLeaf)item->setData(0,Qt::UserRole+2,b["id"].toString());item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(0,b["visible"].toBool(true)?Qt::Checked:Qt::Unchecked);item->setSelected(selected.contains(b["id"].toString()));item->setToolTip(0,uiText("装配路径：")+arrayText(b["assemblyPath"].toArray()," / ")+" / "+b["label"].toString());
  if(openProgress)openProgress(uiText("建立 CAD 装配树"),row+1,rows.size());
 }
 std::function<Qt::CheckState(QTreeWidgetItem*)> aggregate=[&](QTreeWidgetItem* i){if(!i->childCount())return i->checkState(0);int count=0;bool partial=false;for(int k=0;k<i->childCount();++k){auto state=aggregate(i->child(k));count+=state==Qt::Checked;partial|=state==Qt::PartiallyChecked;}auto state=partial||(count>0&&count<i->childCount())?Qt::PartiallyChecked:count==i->childCount()?Qt::Checked:Qt::Unchecked;i->setCheckState(0,state);return state;};for(int k=0;k<world->childCount();++k)aggregate(world->child(k));cad->colorByMaterial(materialMode);updatingGeometryTree=false;
}
void MainWindow::geometrySelectionChanged(){if(updatingGeometryTree)return;inspectingGeometryMaterial=true;QStringList ids;for(auto item:geometryTree->selectedItems())ids<<itemBodies(item);ids.removeDuplicates();cad->select(ids);QSignalBlocker guard(bodies);bodies->clearSelection();bodies->setCurrentCell(-1,-1);for(int row=0;row<snapshot["bodies"].toArray().size();++row)if(ids.contains(snapshot["bodies"].toArray()[row].toObject()["id"].toString())){bodies->setCurrentCell(row,0);break;}refreshInfo();}
void MainWindow::assignMaterial(const QStringList& requested,int material){
 QStringList ids=requested;ids.removeAll("world");if(ids.isEmpty())return;
 if(ids.first().startsWith("CSG_")){
  const auto previous=sourceData;QDomDocument doc;
  if(!doc.setContent(sourceData["geometryXml"].toString()))throw std::runtime_error(uiText("无法读取工程几何 XML"));
  QSet<QString> pending(ids.begin(),ids.end());QHash<QString,QString> fragments;
  for(auto cell=doc.documentElement().firstChildElement("cell");!cell.isNull();cell=cell.nextSiblingElement("cell")){
   if(!pending.remove("CSG_"+cell.attribute("id")))continue;
   if(!singleMaterial(cell))throw std::runtime_error(uiText("该栅元使用层级填充或分布材料，请在几何结构中编辑。"));
   setCellMaterial(cell,material);QDomDocument fragment;fragment.appendChild(fragment.importNode(cell,true));fragments[cell.attribute("id")]=fragment.toString();
  }
  if(!pending.isEmpty())throw std::runtime_error(uiText("工程中找不到所选栅元"));
  sourceData["geometryXml"]=doc.toString(2);
  if(cad->updateCsgMaterials(ids,material,displayGeometryHash(sourceData["geometryXml"].toString()))){
   auto index=sourceData["rawGeometryIndex"].toObject();auto cells=index["cells"].toArray();
   for(int i=0;i<cells.size();++i){
    auto entry=cells[i].toObject();auto id=entry["id"].toString();if(!fragments.contains(id))continue;
    entry["xml"]=fragments.value(id);entry["material"]=material?QString::number(material):QString("void");cells[i]=entry;
   }
   index["cells"]=cells;sourceData["rawGeometryIndex"]=index;snapshot=cad->snapshot();refreshGeometryTree();refreshInfo();mark();return;
  }
  const auto hidden=cad->csgDisplayData()["hiddenCells"].toArray().toVariantList();
  try{reconstruct();}catch(...){sourceData=previous;refreshGeometryTree();refreshInfo();throw;}
  QStringList hiddenIds;for(auto value:hidden)hiddenIds<<value.toString();
  if(!hiddenIds.isEmpty())cad->setVisible(hiddenIds,false);
  cad->select(ids);mark();return;
 }
 if(choices["geometryMode"]->currentText()=="xml"){QSet<int> cells;for(auto row:snapshot["bodies"].toArray())if(ids.contains(row.toObject()["id"].toString()))cells.insert(row.toObject()["cellId"].toInt());for(auto row:snapshot["bodies"].toArray())if(cells.contains(row.toObject()["cellId"].toInt())&&!ids.contains(row.toObject()["id"].toString()))ids<<row.toObject()["id"].toString();}cad->setMaterial(ids,material);
}
void MainWindow::geometryTreeTargets(QStringList& ids,QStringList& nodes) const{
 for(auto item:geometryTree->selectedItems()){
  ids<<itemBodies(item);
  // A single-solid part is represented directly by its occurrence row.
  if(item->data(0,Qt::UserRole).toString().isEmpty()){
   const auto node=item->data(0,Qt::UserRole+5).toJsonObject();
   if(node.contains("id"))nodes<<node["id"].toString();
  }
 }
 ids.removeDuplicates();nodes.removeDuplicates();
}
void MainWindow::deleteGeometryObjects(const QStringList& ids,const QStringList& nodes){
 if(choices["geometryMode"]->currentText()!="csg"||(ids.isEmpty()&&nodes.isEmpty())||ids.contains("world"))return;
 cad->call({{"command","delete_objects"},{"ids",QJsonArray::fromStringList(ids)},{"nodes",QJsonArray::fromStringList(nodes)}});
 sync();refreshInfo();
}
void MainWindow::geometryContextMenu(QPoint point,QStringList ids,QStringList nodes,bool fromTree){
 QMenu menu;
 auto selectMenu=menu.addMenu(uiText("选择"));auto viewport=findChild<NativeViewport*>();
 selectMenu->addAction(uiText("所属几何体"),viewport,&NativeViewport::selectBodies);
 selectMenu->addAction(uiText("所属组件"),viewport,&NativeViewport::selectComponent);
 selectMenu->addAction(uiText("选择同类 / 全选"),viewport,&NativeViewport::selectAllSimilar);
 selectMenu->addAction(uiText("清空选择"),viewport,&NativeViewport::clearSelection);
 auto fit=menu.addAction(uiText("适合全部"));QAction *properties=nullptr,*hide=nullptr;
 if(!ids.isEmpty()){
  menu.addSeparator();properties=menu.addAction(uiText("属性…"));hide=menu.addAction(uiText("隐藏选中项"));
 }
 auto show=menu.addAction(uiText("显示全部"));
 QAction* remove=nullptr;
 QHash<QAction*,QString> assemblyActions;
 if(choices["geometryMode"]->currentText()=="csg"&&!ids.contains("world")&&(!ids.isEmpty()||!nodes.isEmpty())){
  menu.addSeparator();
  remove=menu.addAction(nodes.isEmpty()?uiText("删除所选实体"):uiText("删除所选节点及其全部实体"));
  remove->setObjectName("deleteGeometryObjects");
  if(!fromTree&&ids.size()==1){
   QHash<QString,QJsonObject> byId;
   for(const auto& value:snapshot["cadAssembly"].toArray()){
    const auto node=value.toObject();byId.insert(node["id"].toString(),node);
   }
   QString id;
   for(const auto& body:cad->scene())if(body.data["id"]==ids.first()){id=body.data["assemblyNode"].toString();break;}
   QMenu* assemblies=nullptr;QSet<QString> visited;
   while(byId.contains(id)&&!visited.contains(id)){
    visited.insert(id);const auto node=byId.value(id);
    if(node["kind"]=="assembly"){
     if(!assemblies)assemblies=menu.addMenu(uiText("删除所属装配及其内容"));
     auto action=assemblies->addAction(node["name"].toString());assemblyActions.insert(action,id);
    }
    id=node["parent"].toString();
   }
  }
 }
 auto chosen=menu.exec(point);
 if(!chosen)return;
 if(chosen==remove){protect([&]{deleteGeometryObjects(ids,nodes);});return;}
 if(assemblyActions.contains(chosen)){protect([&]{deleteGeometryObjects({},{assemblyActions.value(chosen)});});return;}
 if(chosen==properties){protect([&]{showGeometryProperties(ids);});return;}
 if(chosen==fit){cad->call({{"command","fit"}});return;}
 if(chosen==hide){cad->setVisible(ids,false);return;}
 if(chosen==show){
  QStringList all{"world"};for(auto b:snapshot["bodies"].toArray())all<<b.toObject()["id"].toString();
  for(auto group:cad->csgDisplayData()["groups"].toArray())all<<"CSG_"+QString::number(group.toObject()["cellId"].toInt());
  cad->setVisible(all,true);
 }
}
void MainWindow::showGeometryProperties(QStringList ids){
 ids.removeDuplicates();if(ids.isEmpty())return;
 QDialog dialog(this);dialog.setObjectName("geometryPropertyDialog");dialog.setWindowTitle(uiText("几何属性"));dialog.resize(640,610);
 auto layout=new QVBoxLayout(&dialog);auto form=new QFormLayout;layout->addLayout(form);
 QSet<QString> selected(ids.begin(),ids.end());QSet<int> materials;
 QHash<QString,QJsonObject> bodyFor;QHash<QString,QString> xmlFor,descriptionFor;
 QStringList labels,cells,universes,paths;bool editable=!selected.contains("world");
 auto record=[&](QString name,QString cell,QString universe,QString path,int material){
  labels<<name;cells<<cell;universes<<universe;if(!path.isEmpty())paths<<path;materials.insert(material);
 };
 for(auto v:snapshot["bodies"].toArray()){
  auto body=v.toObject();if(!selected.contains(body["id"].toString()))continue;
  const auto id=body["id"].toString();bodyFor[id]=body;descriptionFor[id]=body["label"].toString()+" · "+QString::number(body["cellId"].toInt());
  record(body["label"].toString(),QString::number(body["cellId"].toInt()),QString::number(body["universe"].toInt()),arrayText(body["assemblyPath"].toArray()," / "),body["material"].toInt());
 }
 for(auto v:sourceData["rawGeometryIndex"].toObject()["cells"].toArray()){
  auto c=v.toObject();if(!selected.contains("CSG_"+c["id"].toString()))continue;
  const auto id="CSG_"+c["id"].toString();xmlFor[id]=c["xml"].toString();descriptionFor[id]=uiText("栅元 ")+c["id"].toString();
  QDomDocument fragment;editable &= bool(fragment.setContent(c["xml"].toString()))&&singleMaterial(fragment.documentElement());
  record(c["name"].toString(uiText("栅元 ")+c["id"].toString()),c["id"].toString(),c["universe"].toString("0"),{},materialField(fragment.documentElement()).toInt());
 }
 auto field=[&](QString label,QStringList values){
  values.removeDuplicates();if(values.isEmpty())return;
  auto text=new QLineEdit(values.join("、"));text->setReadOnly(true);text->setCursorPosition(0);form->addRow(label,text);
 };
 if(selected.contains("world"))labels<<uiText("世界 World");
 field(uiText("几何对象"),labels);field(uiText("栅元编号"),cells);field("Universe",universes);field(uiText("装配路径"),paths);
 auto combo=new QComboBox;combo->setObjectName("geometryMaterial");form->addRow(uiText("工程材料"),combo);
 QHash<int,QJsonObject> byId;
 auto add=[&](int id,QString name){combo->addItem(StudioAppearance::icon("swatch",StudioAppearance::materialColor(id)),QString("M%1   %2").arg(id).arg(name),id);};
 add(0,uiText("真空"));
 for(auto v:materialPanel->items()){auto m=v.toObject();int id=m["id"].toInt();byId[id]=m;add(id,m["name"].toString());}
 const int current=materials.size()==1?*materials.constBegin():-1;
 if(current>0&&combo->findData(current)<0){combo->insertItem(0,QString(uiText("M%1（工程材料缺失）")).arg(current));}
 if(current<0||!editable)combo->insertItem(0,editable?uiText("多种材料（保持原值）"):uiText("不适用"));
 const int index=editable?combo->findData(current):-1;combo->setCurrentIndex(index<0?0:index);combo->setEnabled(editable);
 auto object=new QComboBox;object->setObjectName("geometryInspectionObject");
 for(const auto& id:ids)object->addItem(id=="world"?uiText("世界 World"):descriptionFor.value(id,id),id);
 if(ids.size()>1)form->addRow(uiText("查看对象"),object);else{object->setParent(&dialog);object->hide();}
 auto info=new QPlainTextEdit;info->setObjectName("geometryInspectionText");info->setReadOnly(true);layout->addWidget(info,1);
 auto update=[&]{
  const QString id=object->currentData().toString();
  const auto details=geometryDetailsFor(id,bodyFor.value(id),xmlFor.value(id));
  QString text=details.first+uiText("\n\n几何表达式\n")+details.second;
  const auto value=combo->currentData();
  if(editable&&value.isValid()){
   const auto mat=value.toInt();
   const QString preview=!mat?uiText("M0 真空 · OpenMC void"):DefinitionInfo::summary(DefinitionInfo::Kind::Material,byId.value(mat));
   text+=uiText("\n\n材料配置\n")+preview;
  }else if(!editable&&!selected.contains("world"))text+=uiText("\n\n该栅元使用层级填充或分布材料，可在几何结构中编辑。");
  info->setPlainText(text);
 };
 connect(object,&QComboBox::currentIndexChanged,&dialog,update);
 connect(combo,&QComboBox::currentIndexChanged,&dialog,update);update();
 auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);
 connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
 if(dialog.exec()==QDialog::Accepted&&editable&&combo->currentData().isValid()&&combo->currentData().toInt()!=current)
  assignMaterial(ids,combo->currentData().toInt());
}
QPair<QString,QString> MainWindow::geometryDetailsFor(const QString& objectId,const QJsonObject& b,const QString& xml) const{
 if(objectId=="world"){
  return {uiText("名称：世界 World\n类型：世界边界框\n显示状态：")+QString(cad->isWorldVisible()?uiText("显示"):uiText("隐藏"))+
          uiText("\n包围盒 mm：")+arrayText(cad->worldBounds()),
          uiText("世界框为边界几何，单独控制可见性。输运边界按工程中的世界半径和中心生成。")};
 }
 if(!xml.isEmpty())return {uiText("原始 OpenMC 完整节点：\n")+xml,xml};
 if(b.isEmpty())return {{},uiText("选择树或视图中的几何体，查看对应表达式。")};
 QStringList lines;
 auto append=[&](const QString& label,const QString& value){lines<<label+"："+value;};
 const int id=b["cellId"].toInt(),mat=b["material"].toInt();
 append(uiText("几何编号"),QString::number(id));
 append(uiText("名称"),b["label"].toString());
 append(uiText("几何类型"),b["role"]=="profile"?uiText("构造轮廓（不参与输运）"):uiText("几何体"));
 append(uiText("材料编号"),QString::number(mat));
 QString density=mat==0?uiText("空区"):uiText("材料未加载"),name=mat==0?"Void":uiText("未加载");
 for(const auto& value:materialPanel->items()){
  const auto m=value.toObject();
  if(m["id"].toInt()!=mat)continue;
  name=m["name"].toString();
  density=m["densityUnits"]=="sum"?uiText("sum（按组分原子数密度）"):
      QString::number(m["density"].toDouble(),'g',10)+" "+m["densityUnits"].toString("g/cm3");
  break;
 }
 append(uiText("材料"),name);
 append(uiText("材料密度"),density);
 append("Universe / u",QString::number(b["universe"].toInt()));
 append(uiText("u 层级路径"),b["universePath"].isArray()?arrayText(b["universePath"].toArray()," → "):uiText("0（根层级）"));
 auto path=b["assemblyPath"].toArray();path.append(b["label"]);
 append(uiText("装配路径"),arrayText(path," / "));
 append(uiText("实例路径"),b["instancePath"].toString("—"));
 append(uiText("体积"),QString::number(b["volume_cm3"].toDouble(),'g',12)+" cm³");
 append(uiText("表面积"),QString::number(b["area_cm2"].toDouble(),'g',12)+" cm²");
 const auto placement=b["placement"].toObject();
 append(uiText("放置位置 mm"),arrayText(placement["position_mm"].toArray()));
 append(uiText("放置姿态矩阵"),arrayText(placement["rotation"].toArray()));
 append(uiText("质心 mm"),arrayText(b["centerOfMass_mm"].toArray()));
 append(uiText("包围盒 cm"),arrayText(b["bounds"].toArray()));
 append(uiText("拓扑"),QString(uiText("%1 实体 / %2 面 / %3 边")).arg(b["solids"].toInt()).arg(b["faces"].toInt()).arg(b["edges"].toInt()));
 if(!b["valid"].toBool(true))append(uiText("拓扑检查"),uiText("不通过"));
 if(b.contains("displayWarning"))append(uiText("显示提示"),b["displayWarning"].toString());
 const auto detail=cad->selectionInfo();
 append(uiText("选择模式"),detail["mode"].toString());
 if(detail.contains("selected_area_cm2"))append(uiText("选中面面积 cm²"),QString::number(detail["selected_area_cm2"].toDouble()));
 if(detail.contains("selected_length_mm"))append(uiText("选中边长度 mm"),QString::number(detail["selected_length_mm"].toDouble()));
 QString expression=b["expression"].toString();
 if(choices["geometryMode"]->currentText()=="xml"){
  QDomDocument doc;doc.setContent(sourceData["geometryXml"].toString());QStringList cellExpressions;
  const auto instancePath=b["instancePath"].toString().split('/');
  for(auto cell=doc.documentElement().firstChildElement("cell");!cell.isNull();cell=cell.nextSiblingElement("cell")){
   if(instancePath.contains(cell.attribute("id")))
    cellExpressions<<QString("Cell %1 · U %2\n%3").arg(cell.attribute("id"),cell.attribute("universe","0"),cell.attribute("region",cell.firstChildElement("region").text()));
  }
  if(!cellExpressions.isEmpty())expression=cellExpressions.join("\n\n")+uiText("\n\n各表达式位于对应 Universe 坐标系，逐级应用放置变换与父区域裁剪。");
 }else if(exportedExpressions.contains(id))expression=uiText("已导出 OpenMC 区域表达式：\n")+exportedExpressions.value(id);
 else if(b.contains("csg"))expression=uiText("CSG 定义（实际曲面编号在导出后给出）：\n")+QString::fromUtf8(QJsonDocument(b["csg"].toObject()).toJson(QJsonDocument::Indented));
 if(expression.isEmpty())expression=uiText("原生 OpenCASCADE BRep\n尚未转换为 OpenMC CSG。");
 return {lines.join('\n'),expression};
}
void MainWindow::showGeometryDetails(){
 if(!geometryProperties)return;
 const auto item=geometryTree->currentItem();
 const bool raw=item && item->isSelected() && item->data(0,Qt::UserRole+4).isValid();
 const auto ids=cad->selectedIds();
 QJsonObject body;QString objectId,xml;
 if(raw){objectId=item->data(0,Qt::UserRole).toString();xml=item->data(0,Qt::UserRole+4).toString();}
 else if(ids==QStringList{"world"})objectId="world";
 else{
  const auto rows=snapshot["bodies"].toArray();
  const int index=bodies->currentRow();
  if(index>=0&&index<rows.size()){
   const auto row=rows[index].toObject();
   if(ids.isEmpty()||ids.contains(row["id"].toString()))body=row;
  }
  if(body.isEmpty()&&!ids.isEmpty())for(const auto row:rows){
   const auto candidate=row.toObject();
   if(ids.contains(candidate["id"].toString())){body=candidate;break;}
  }
  objectId=body.value("id").toString();
  if(body.isEmpty()&&!ids.isEmpty()&&ids.first().startsWith("CSG_")){
   objectId=ids.first();
   for(const auto row:sourceData["rawGeometryIndex"].toObject()["cells"].toArray()){
    const auto cell=row.toObject();
    if("CSG_"+cell["id"].toString()==objectId){xml=cell["xml"].toString();break;}
   }
  }
 }
 const auto details=geometryDetailsFor(objectId,body,xml);
 geometryProperties->setPlainText(details.first);
 geometryExpression->setPlainText(details.second);
}
