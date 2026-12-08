#include "StudioAppearance.h"
#include <QtXml>
QIcon StudioAppearance::icon(QString type,QColor color){
 if(!color.isValid())color=type=="world"?QColor("#4b9caf"):type=="assembly"?QColor("#d4a34f"):QColor("#659fc9");
 QPixmap image(24,24);image.fill(Qt::transparent);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(color.darker(140),1.1));
 if(type=="rectangle"||type=="circle"||type=="polygon"){p.setPen(QPen(QColor("#287d97"),1.8));p.setBrush(QColor("#d5eef1"));if(type=="rectangle")p.drawRoundedRect(3,5,18,14,1,1);else if(type=="circle")p.drawEllipse(3,3,18,18);else p.drawPolygon(QPolygonF{QPointF(7,3),QPointF(17,3),QPointF(22,12),QPointF(17,21),QPointF(7,21),QPointF(2,12)});}
 else if(type=="extrude"||type=="push_pull"){p.setBrush(QColor("#b6d4e4"));p.drawPolygon(QPolygonF{QPointF(3,15),QPointF(11,11),QPointF(21,15),QPointF(13,21)});p.setPen(QPen(QColor("#258b77"),2.5));p.drawLine(12,15,12,3);p.drawLine(12,3,8,7);p.drawLine(12,3,16,7);}
 else if(type=="rotate"){p.setPen(QPen(QColor("#368f9c"),2.5));p.drawArc(3,3,18,18,30*16,280*16);p.drawLine(21,7,16,7);p.drawLine(21,7,20,2);}
 else if(type=="scale"){p.setBrush(QColor("#cfe2f3"));p.drawRect(3,12,9,9);p.setPen(QPen(QColor("#3c83ad"),2));p.drawLine(10,14,21,3);p.drawLine(21,3,14,3);p.drawLine(21,3,21,10);}
 else if(type=="grid"||type=="radial"){p.setBrush(QColor("#72afc5"));for(int x:{3,14})for(int y:{3,14})p.drawRoundedRect(x,y,7,7,1,1);}
 else if(type=="slice"){p.setBrush(QColor("#c2d8e7"));p.drawRect(4,3,16,18);p.setPen(QPen(QColor("#d48c35"),2.5));p.drawLine(1,16,23,8);}
 else if(type=="delete"){p.setPen(QPen(QColor("#bf5252"),3,Qt::SolidLine,Qt::RoundCap));p.drawLine(5,5,19,19);p.drawLine(19,5,5,19);}
 else if(type=="copy"){p.setBrush(QColor("#eef6fb"));p.drawRoundedRect(3,3,12,15,1,1);p.setBrush(QColor("#b4d1e8"));p.drawRoundedRect(9,8,12,14,1,1);}
 else if(type=="measure"){p.setBrush(QColor("#eedbad"));p.drawRoundedRect(2,7,20,11,1,1);for(int x:{6,10,14,18})p.drawLine(x,7,x,x%4==2?14:11);}
 else if(type=="swatch"){p.setRenderHint(QPainter::Antialiasing,false);p.setPen(color.darker(125));p.setBrush(color);p.drawRect(1,1,21,21);}
 else if(type=="source"){
  p.setPen(QPen(color.darker(145),1.8,Qt::SolidLine,Qt::RoundCap));p.setBrush(color);
  p.drawEllipse(QPointF(12,12),4.,4.);
  for(int i=0;i<8;++i){p.save();p.translate(12,12);p.rotate(i*45.);p.drawLine(0,7,0,10);p.restore();}
 }
 else if(type=="material"){QRadialGradient gradient(9,7,16);gradient.setColorAt(0,color.lighter(165));gradient.setColorAt(1,color.darker(125));p.setBrush(gradient);p.drawEllipse(QRectF(3,3,18,18));}
 else if(type=="world"){p.setBrush(QColor(color.red(),color.green(),color.blue(),28));p.drawEllipse(QRectF(2,2,20,20));p.drawEllipse(QRectF(7,2,10,20));p.drawEllipse(QRectF(2,8,20,8));}
 else if(type=="assembly"){p.setBrush(color);p.drawRoundedRect(2,7,20,14,2,2);p.setBrush(color.lighter(120));p.drawRoundedRect(2,4,10,5,1,1);}
 else if(type=="mesh"){p.setBrush(color.lighter(160));p.drawRoundedRect(3,3,18,18,2,2);for(int i:{9,15}){p.drawLine(i,3,i,21);p.drawLine(3,i,21,i);}}
 else if(type=="edge"){p.setPen(QPen(color,3,Qt::SolidLine,Qt::RoundCap));p.drawLine(4,18,20,6);p.setBrush(Qt::white);p.drawEllipse(QPoint(4,18),2,2);p.drawEllipse(QPoint(20,6),2,2);}
 else {QPolygonF top{QPointF(3,7),QPointF(12,2),QPointF(21,7),QPointF(12,12)};QPolygonF left{QPointF(3,7),QPointF(12,12),QPointF(12,22),QPointF(3,17)};QPolygonF right{QPointF(12,12),QPointF(21,7),QPointF(21,17),QPointF(12,22)};p.setBrush(color.lighter(135));p.drawPolygon(top);p.setBrush(color);p.drawPolygon(left);p.setBrush(color.darker(115));p.drawPolygon(right);}
 return QIcon(image);
}
QString StudioAppearance::category(const QJsonObject& o,bool material){
 if(!o["category"].toString().isEmpty())return o["category"].toString();
 if(material){auto name=o["name"].toString().toLower();if(name.contains("气")||name.contains("helium")||name.contains("air"))return "气体";if(name.contains("聚")||name.contains("poly")||name.contains("有机"))return "有机物";for(auto n:o["nuclides"].toArray()){auto name=n.toObject()["name"].toString();if(QRegularExpression("^(Fe|Al|Cu|W|Ni|Cr|Pb|Ti|Zr|Be|Mo)[0-9]*$").match(name).hasMatch())return "金属与合金";}return "无机物与其他";}
 auto type=o["type"].toString();if(type=="independent")return "独立源";if(type=="file")return "文件源";if(type=="compiled")return "编译源";
 QStringList filters;for(auto f:o["filters"].toArray())filters<<f.toObject()["type"].toString();if(o.contains("xml")){QDomDocument d;d.setContent(o["xml"].toString());auto root=d.documentElement();auto refs=root.firstChildElement("tally").firstChildElement("filters").text().split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);for(auto e=root.firstChildElement("filter");!e.isNull();e=e.nextSiblingElement("filter"))if(refs.contains(e.attribute("id")))filters<<e.attribute("type");}
 for(auto f:filters)if(f.startsWith("mesh"))return "网格类";for(auto f:filters)if(f.startsWith("cell")||f=="distribcell")return "栅元类";if(filters.contains("surface"))return "表面与电流类";if(filters.contains("material"))return "材料类";if(filters.contains("energy")||filters.contains("energyout"))return "能谱与响应类";return "全局与其他";
}
