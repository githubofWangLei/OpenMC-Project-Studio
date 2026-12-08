#include "StudioLanguage.h"
#include "SourceConfig.h"
#include "XmlImport.h"
#include <QtXml>
#include <cmath>
QJsonObject sourceSpatialPreset(const QString& kind,QJsonArray pos,QJsonArray lo,QJsonArray hi,double radius,double height){
 auto fixed=[](double x){return QJsonObject{{"type","discrete"},{"x",QJsonArray{x}},{"p",QJsonArray{1.0}}};};
 auto uniform=[](double a,double b){return QJsonObject{{"type","uniform"},{"a",a},{"b",b}};};
 if(kind=="point")return {{"type","point"},{"xyz",pos}};
 if(kind=="box"||kind=="rectangle"){
  int fixedAxes=0;QJsonObject space{{"type","cartesian"}};
  for(int i=0;i<3;++i){
   double a=lo.at(i).toDouble(),b=hi.at(i).toDouble();
   if(b<a)throw std::runtime_error(uiText("空间上界应大于或等于下界"));
   if(a==b)++fixedAxes;
   space[QString("xyz").mid(i,1)]=a==b?fixed(a):uniform(a,b);
  }
  if(kind=="rectangle"){
   if(fixedAxes!=1)throw std::runtime_error(uiText("矩形面源需要一个轴的上下界相等，其余两轴有宽度"));
   return space;
  }
  if(fixedAxes)throw std::runtime_error(uiText("长方体源的三个方向均需有宽度"));
  return {{"type","box"},{"lower_left",lo},{"upper_right",hi}};
 }
 const bool sphere=kind=="sphere";
 QJsonObject r{{"type","powerlaw"},{"a",0.},{"b",radius},{"n",sphere?2.:1.}};
 QJsonObject space{{"type",sphere?"spherical":"cylindrical"},{"origin",pos},{"r",r},{"phi",uniform(0.,2*std::acos(-1.))}};
 if(sphere)space["cos_theta"]=uniform(-1,1);
 else space["z"]=kind=="disk"?fixed(0):uniform(-height/2,height/2);
 return space;
}
QJsonObject legacyPointSource(const QJsonObject& cfg){
 auto direction=cfg["direction"].toArray();if(direction.size()!=3)direction={0,0,1};
 auto position=cfg["source"].toArray();if(position.size()!=3)position={0,0,0};
 bool directional=cfg["directional"].toBool()||cfg["angular"].toString()=="directional";
 return {{"id",1},{"name",uiText("点源")},{"type","independent"},{"particle",cfg["particle"].toString("neutron")},{"strength",1.0},
 {"space",QJsonObject{{"type","point"},{"xyz",position}}},{"angle",directional?QJsonObject{{"type","monodirectional"},{"reference_uvw",direction}}:QJsonObject{{"type","isotropic"}}},
 {"energy",QJsonObject{{"type","discrete"},{"x",QJsonArray{cfg["energy"].toDouble(14e6)}},{"p",QJsonArray{1.0}}}}};
}
QJsonArray importSourceConfig(const QString& path){
 if(QFileInfo(path).suffix().compare("h5",Qt::CaseInsensitive)==0||QFileInfo(path).suffix().compare("hdf5",Qt::CaseInsensitive)==0)return {QJsonObject{{"id",1},{"name",QFileInfo(path).fileName()},{"category","文件源"},{"type","file"},{"filename",QFileInfo(path).absoluteFilePath()},{"strength",1.0}}};
 QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("无法读取源文件"));auto bytes=f.readAll();
 if(QFileInfo(path).suffix().compare("json",Qt::CaseInsensitive)==0){QJsonParseError e;auto doc=QJsonDocument::fromJson(bytes,&e);if(e.error!=QJsonParseError::NoError)throw std::runtime_error(uiText("源JSON格式无效"));auto a=doc.isArray()?doc.array():doc.object().contains("sources")?doc.object()["sources"].toArray():QJsonArray{doc.object()};return a;}
 auto text=XmlImport::resolveFiles(QString::fromUtf8(bytes),QFileInfo(path).absolutePath());return sourcesFromXml(text,QFileInfo(path).fileName());
}
QJsonArray sourcesFromXml(const QString& text,const QString& name){
 QDomDocument doc;doc.setContent(text);auto root=doc.documentElement();if(root.tagName()=="model")root=root.firstChildElement("settings");if(root.tagName()!="settings"&&root.tagName()!="sources"&&root.tagName()!="source")throw std::runtime_error(uiText("需要source、sources、settings或model XML"));QJsonArray rows;auto add=[&](QDomElement source){QDomDocument context;auto s=context.createElement("settings");context.appendChild(s);for(auto mesh=root.firstChildElement("mesh");!mesh.isNull();mesh=mesh.nextSiblingElement("mesh"))s.appendChild(context.importNode(mesh,true));s.appendChild(context.importNode(source,true));rows.append(QJsonObject{{"id",rows.size()+1},{"name",name+QString(" / Source %1").arg(rows.size()+1)},{"category","导入源"},{"xml",context.toString(2)}});};if(root.tagName()=="source")add(root);else for(auto source=root.firstChildElement("source");!source.isNull();source=source.nextSiblingElement("source"))add(source);if(rows.isEmpty())throw std::runtime_error(uiText("文件中没有粒子源"));return rows;
}
bool editSourceConfig(QWidget* parent,QJsonObject& value){
 QDialog dialog(parent);dialog.setWindowTitle(uiText("粒子源定义 · cm / eV / s"));dialog.resize(850,700);auto layout=new QVBoxLayout(&dialog);auto tabs=new QTabWidget;layout->addWidget(tabs);auto basic=new QWidget;auto form=new QFormLayout(basic);auto name=new QLineEdit(value["name"].toString(uiText("自由定义源")));auto particle=new QComboBox;particle->addItems({"neutron","photon","electron","positron"});particle->setCurrentText(value["particle"].toString("neutron"));auto strength=new QDoubleSpinBox;strength->setRange(0,1e30);strength->setDecimals(8);strength->setValue(value["strength"].toDouble(1));form->addRow(uiText("名称"),name);form->addRow(uiText("粒子"),particle);form->addRow(uiText("相对强度"),strength);
 auto spatial=new QComboBox;
 for(const auto& option:QList<QPair<QString,QString>>{{uiText("点源"),"point"},{uiText("长方体体源"),"box"},{uiText("矩形面源"),"rectangle"},{uiText("圆盘面源（XY）"),"disk"},{uiText("球体体源"),"sphere"},{uiText("圆柱体源（Z 轴）"),"cylinder"}})
  spatial->addItem(option.first,option.second);
 auto so=value["space"].toObject();
 auto kind=so["type"].toString("point");
 QJsonArray pos=so[kind=="point"?"xyz":"origin"].toArray(),lo=so["lower_left"].toArray(),hi=so["upper_right"].toArray();
 double savedRadius=so["r"].toObject()["b"].toDouble(5),savedHeight=2*so["z"].toObject()["b"].toDouble(5);
 bool preset=kind=="point"||kind=="box";
 if(kind=="cartesian"){
  for(const auto axis:{"x","y","z"}){
   auto d=so.value(axis).toObject();
   double x=d["x"].toArray().at(0).toDouble();
   lo.append(d.value("a").toDouble(x));hi.append(d.value("b").toDouble(x));
  }
  kind="rectangle";
 }else if(kind=="spherical")kind="sphere";
 else if(kind=="cylindrical")kind=so["z"].toObject()["type"]=="discrete"?"disk":"cylinder";
 if(!preset&&QStringList{"rectangle","sphere","cylinder","disk"}.contains(kind)){
  try{preset=sourceSpatialPreset(kind,pos,lo,hi,savedRadius,savedHeight)==value["space"].toObject();}catch(const std::exception&){}
 }
 spatial->setCurrentIndex(qMax(0,spatial->findData(kind)));
 auto vector=[](QJsonArray a,QString fallback){QStringList list;for(auto v:a)list<<QString::number(v.toDouble(),'g',14);return list.isEmpty()?fallback:list.join(", ");};
 auto position=new QLineEdit(vector(pos,"0,0,0"));auto lower=new QLineEdit(vector(lo,"-5,-5,-5"));auto upper=new QLineEdit(vector(hi,"5,5,5"));
 auto dimension=[&](double v){auto spin=new QDoubleSpinBox;spin->setDecimals(6);spin->setRange(.000001,1e8);spin->setValue(v);return spin;};
 auto radius=dimension(savedRadius),height=dimension(savedHeight);
 form->addRow(uiText("空间分布"),spatial);form->addRow(uiText("中心位置 cm"),position);form->addRow(uiText("下界 cm"),lower);form->addRow(uiText("上界 cm"),upper);
 form->addRow(uiText("半径 cm"),radius);form->addRow(uiText("高度 cm"),height);
 auto spatialFields=[=]{
  auto k=spatial->currentData().toString();bool corners=k=="rectangle"||k=="box";
  form->setRowVisible(lower,corners);form->setRowVisible(upper,corners);form->setRowVisible(position,!corners);
  form->setRowVisible(radius,k=="disk"||k=="sphere"||k=="cylinder");form->setRowVisible(height,k=="cylinder");
 };
 spatialFields();
 QObject::connect(spatial,&QComboBox::currentIndexChanged,&dialog,[=]{
  if(spatial->currentData()=="rectangle"&&lower->text()=="-5,-5,-5"&&upper->text()=="5,5,5"){lower->setText("-5,-5,0");upper->setText("5,5,0");}
  spatialFields();
 });
 auto angular=new QComboBox;angular->addItems({"isotropic","monodirectional"});auto ao=value["angle"].toObject();angular->setCurrentText(ao["type"].toString("isotropic"));auto direction=new QLineEdit(vector(ao["reference_uvw"].toArray(),"0,0,1"));form->addRow(uiText("角分布"),angular);form->addRow(uiText("方向"),direction);auto energy=new QComboBox;energy->addItems({"discrete","watt","maxwell","uniform","normal","tabular"});energy->setCurrentText(value["energy"].toObject()["type"].toString("discrete"));auto energyData=new QPlainTextEdit;auto eo=value["energy"].toObject();if(eo.isEmpty())eo={{"type","discrete"},{"x",QJsonArray{14e6}},{"p",QJsonArray{1.}}};energyData->setPlainText(QJsonDocument(eo).toJson());energyData->setMaximumHeight(140);form->addRow(uiText("能量分布"),energy);form->addRow(uiText("能量参数 JSON"),energyData);QObject::connect(energy,&QComboBox::currentTextChanged,&dialog,[energyData](QString t){QJsonObject o{{"type",t}};if(t=="discrete")o={{"type",t},{"x",QJsonArray{14e6}},{"p",QJsonArray{1.}}};if(t=="watt")o={{"type",t},{"a",988000.},{"b",2.249e-6}};if(t=="maxwell")o={{"type",t},{"theta",1.2895e6}};if(t=="uniform")o={{"type",t},{"a",0.},{"b",14e6}};if(t=="normal")o={{"type",t},{"mean_value",14e6},{"std_dev",1e5}};if(t=="tabular")o={{"type",t},{"x",QJsonArray{1e6,14e6}},{"p",QJsonArray{1.,1.}},{"interpolation","linear-linear"}};energyData->setPlainText(QJsonDocument(o).toJson());});tabs->addTab(basic,uiText("常用分布"));auto advanced=new QPlainTextEdit;advanced->setPlainText(QJsonDocument(value).toJson(QJsonDocument::Indented));tabs->addTab(advanced,uiText("完整 JSON / 原始XML"));auto note=new QLabel(uiText("常用页编辑点源、面源和体源；高级JSON支持空间、角度、能量、时间、约束、多源强度及xml原生定义。导入的XML、文件源请在高级页编辑。库示例是官方用法的可编辑适配，按实际模型调整范围。"));note->setWordWrap(true);layout->addWidget(note);bool raw=value.contains("xml")||value["type"].toString("independent")!="independent";bool advancedDistribution=!preset||!QStringList{"isotropic","monodirectional"}.contains(value["angle"].toObject()["type"].toString("isotropic"))||!QStringList{"discrete","watt","maxwell","uniform","normal","tabular"}.contains(value["energy"].toObject()["type"].toString("discrete"));if(raw)tabs->setTabEnabled(0,false);if(raw||advancedDistribution)tabs->setCurrentIndex(1);auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{try{QJsonObject o=value;if(tabs->currentIndex()==1){QJsonParseError e;auto d=QJsonDocument::fromJson(advanced->toPlainText().toUtf8(),&e);if(e.error!=QJsonParseError::NoError||!d.isObject())throw std::runtime_error(uiText("需要完整JSON对象"));o=d.object();}else{auto read=[](QString text){QJsonArray a;for(auto p:text.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts)){bool ok;auto n=p.toDouble(&ok);if(!ok||!std::isfinite(n))throw std::runtime_error(uiText("坐标需要有限数值"));a.append(n);}if(a.size()!=3)throw std::runtime_error(uiText("需要三个分量"));return a;};QJsonParseError e;auto d=QJsonDocument::fromJson(energyData->toPlainText().toUtf8(),&e);if(e.error!=QJsonParseError::NoError||!d.isObject())throw std::runtime_error(uiText("能量参数需要JSON对象"));o.remove("xml");o["name"]=name->text();o["type"]="independent";o["particle"]=particle->currentText();o["strength"]=strength->value();const auto k=spatial->currentData().toString();
 const bool corners=k=="rectangle"||k=="box";
 o["space"]=sourceSpatialPreset(k,corners?QJsonArray{}:read(position->text()),corners?read(lower->text()):QJsonArray{},corners?read(upper->text()):QJsonArray{},radius->value(),height->value());o["angle"]=angular->currentText()=="isotropic"?QJsonObject{{"type","isotropic"}}:QJsonObject{{"type","monodirectional"},{"reference_uvw",read(direction->text())}};o["energy"]=d.object();}if(o["id"].toInt()<=0)throw std::runtime_error(uiText("源列表编号必须为正数"));value=o;dialog.accept();}catch(const std::exception& e){QMessageBox::warning(&dialog,uiText("源定义错误"),QString::fromUtf8(e.what()));}});return dialog.exec()==QDialog::Accepted;
}
