#include "StudioLanguage.h"
#include "MainWindow.h"
#include <cmath>
void MainWindow::simpleCadCommand(const QString& command){
 if(choices["geometryMode"]->currentText()!="csg")throw std::runtime_error(uiText("请先明确切换为csg几何来源，再编辑CAD实体"));
 if(command=="push_pull"){cad->beginDirectEdit("push_pull");return;}
 if(command=="delete"){
  QStringList ids,nodes;geometryTreeTargets(ids,nodes);
  if(!nodes.isEmpty())deleteGeometryObjects(ids,nodes);
  else{cad->call({{"command","delete_selection"}});sync();refreshInfo();}
  return;
 }
 if(command=="measure"){infoTabs->setCurrentIndex(0);showGeometryDetails();appendLog(uiText("当前选择测量：")+QString::fromUtf8(QJsonDocument(cad->selectionInfo()).toJson()));return;}
 QJsonObject defaults;QString help;
 if(command=="rectangle"){defaults={{"plane","XY"},{"origin",QJsonArray{0,0,0}},{"width",40},{"height",30}};help=uiText("在指定工作平面创建矩形面，长度单位mm。");}
 if(command=="circle"){defaults={{"plane","XY"},{"origin",QJsonArray{0,0,0}},{"radius",10}};help=uiText("在指定工作平面创建圆面，可继续拉伸。");}
 if(command=="polygon"){defaults={{"plane","XY"},{"origin",QJsonArray{0,0,0}},{"radius",15},{"sides",6}};help=uiText("创建正多边形面。");}
 if(command=="push_pull"){defaults={{"distance",10}};help=uiText("在面选择模式选中一个平面。正值沿外法线拉伸，负值向内推入；mm。");}
 if(command=="extrude"){defaults={{"direction",QJsonArray{0,0,20}}};help=uiText("选中矩形、圆或多边形面，沿方向向量拉伸，mm。");}
 if(command=="rotate"){defaults={{"axis","Z"},{"angle",45},{"pivot","Selection"}};help=uiText("轴X/Y/Z；角度为度；中心Selection/Each/Origin。");}
 if(command=="scale"){defaults={{"factors",QJsonArray{1.2,1.2,1.2}},{"pivot","Selection"}};help=uiText("世界坐标系缩放。三个比例必须大于0；中心Selection/Each/Origin。");}
 if(command=="grid"){defaults={{"counts",QJsonArray{3,1,1}},{"spacing",QJsonArray{50,0,0}}};help=uiText("线性/矩形阵列，数量包含原件，间距mm。");}
 if(command=="radial"){defaults={{"count",6},{"axis",QJsonArray{0,0,1}},{"center",QJsonArray{0,0,0}},{"angle",360}};help=uiText("绕指定轴圆周阵列，数量包含原件，角度为度。");}
 if(command=="slice"){defaults={{"axis","Z"},{"offset",0}};help=uiText("以选中体包围盒中心为基准按平面剖分，偏移mm；轴X/Y/Z/Main。");}
 if(command=="loft"){defaults={{"solid",true},{"ruled",false}};help=uiText("按几何树顺序选择至少两个封闭轮廓，放样为实体。");}
 if(command=="sweep"){defaults={{"solid",true}};help=uiText("按几何树顺序选择截面与路径，执行SimpleCAD扫掠。");}
 if(command!="delete"&&command!="copy"){
  QDialog dialog(this);dialog.setWindowTitle("SimpleCAD · "+command);dialog.resize(560,460);auto layout=new QVBoxLayout(&dialog);auto note=new QLabel(help);note->setWordWrap(true);layout->addWidget(note);auto text=new QPlainTextEdit(QString::fromUtf8(QJsonDocument(defaults).toJson(QJsonDocument::Indented)));layout->addWidget(text);auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);if(dialog.exec()!=QDialog::Accepted)return;QJsonParseError error;auto doc=QJsonDocument::fromJson(text->toPlainText().toUtf8(),&error);if(error.error!=QJsonParseError::NoError||!doc.isObject())throw std::runtime_error(uiText("操作参数必须是有效JSON对象"));defaults=doc.object();
 }
 cad->setCompatibilityPython(line("freecad"));cad->call({{"command","simplecad"},{"tool",command},{"arguments",defaults}});sync();refreshInfo();
}
