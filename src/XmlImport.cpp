#include "XmlImport.h"
#include <QtXml>
#include <stdexcept>
namespace {
QString xml(const QDomElement& element){QDomDocument d;d.appendChild(d.importNode(element,true));return d.toString(2);}
QString value(const QDomElement& e,const QString& key,const QString& fallback={}){return e.hasAttribute(key)?e.attribute(key):e.firstChildElement(key).isNull()?fallback:e.firstChildElement(key).text().trimmed();}
QDomElement section(const QDomElement& root,const QString& tag){return root.tagName()==tag?root:root.firstChildElement(tag);}
QDomDocument document(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("无法读取 XML");auto bytes=f.readAll();if(bytes.toUpper().contains("<!DOCTYPE")||bytes.toUpper().contains("<!ENTITY"))throw std::runtime_error("XML 不接受 DTD / 实体声明");QDomDocument d;QString message;int line,column;if(!d.setContent(bytes,&message,&line,&column))throw std::runtime_error(QString("XML 第 %1 行：%2").arg(line).arg(message).toStdString());return d;}
}
QJsonObject XmlImport::read(const QString& path){
 auto d=document(path);auto root=d.documentElement();QJsonObject out;QJsonArray materials,tallies;
 // Preserve source context when relative mesh/source files are later copied
 // into a different exported project directory.
 std::function<void(QDomElement)> paths=[&](QDomElement e){for(QString attr:{"filename","file","library"})if(e.tagName()!="plot"&&e.hasAttribute(attr)&&QDir::isRelativePath(e.attribute(attr)))e.setAttribute(attr,QFileInfo(path).dir().absoluteFilePath(e.attribute(attr)));for(auto c=e.firstChildElement();!c.isNull();c=c.nextSiblingElement()){if(e.tagName()!="plot"&&(c.tagName()=="filename"||c.tagName()=="weight_windows_file")&&!c.text().isEmpty()&&QDir::isRelativePath(c.text())){auto resolved=QFileInfo(path).dir().absoluteFilePath(c.text());while(!c.firstChild().isNull())c.removeChild(c.firstChild());c.appendChild(d.createTextNode(resolved));}else paths(c);}};paths(root);
 auto mats=section(root,"materials");
 for(auto e=mats.firstChildElement("material");!e.isNull();e=e.nextSiblingElement("material")){
  bool ok;int id=value(e,"id").toInt(&ok);if(!ok||id<=0)throw std::runtime_error("材料 ID 无效");
  QJsonArray components,sab;QString basis="ao";
  for(auto n=e.firstChildElement();!n.isNull();n=n.nextSiblingElement()){
   if(n.tagName()=="nuclide"||n.tagName()=="element"){basis=n.hasAttribute("wo")?"wo":"ao";components.append(QJsonObject{{"type",n.tagName()},{"name",n.attribute("name")},{"fraction",n.attribute(basis).toDouble()}});}
   if(n.tagName()=="sab")sab.append(n.attribute("name"));
  }
  auto density=e.firstChildElement("density");
  materials.append(QJsonObject{{"id",id},{"name",value(e,"name","Material "+QString::number(id))},{"density",density.attribute("value").toDouble()},{"densityUnits",density.attribute("units")},{"fractionType",basis},{"nuclides",components},{"sab",sab},{"xml",xml(e)},{"origin",QFileInfo(path).fileName()}});
 }
 auto ts=section(root,"tallies");
 for(auto e=ts.firstChildElement("tally");!e.isNull();e=e.nextSiblingElement("tally")){
  bool ok;int id=value(e,"id").toInt(&ok);if(!ok||id<=0)throw std::runtime_error("Tally ID 无效");
  QDomDocument context;auto copied=context.importNode(ts,true).toElement();context.appendChild(copied);
  for(auto t=copied.firstChildElement("tally");!t.isNull();){auto next=t.nextSiblingElement("tally");if(value(t,"id").toInt()!=id)copied.removeChild(t);t=next;}
  QJsonArray scores;for(auto s:value(e,"scores").split(QRegularExpression("\\s+"),Qt::SkipEmptyParts))scores.append(s);
  tallies.append(QJsonObject{{"id",id},{"name",value(e,"name","Tally "+QString::number(id))},{"scores",scores},{"xml",context.toString(2)},{"origin",QFileInfo(path).fileName()}});
 }
 if(!mats.isNull()){out["materials"]=materials;out["materialsXml"]=xml(mats);}if(!ts.isNull()){out["tallies"]=tallies;out["talliesXml"]=xml(ts);}
 auto crossSections=mats.firstChildElement("cross_sections").text().trimmed();if(!crossSections.isEmpty())out["crossSections"]=QDir::isRelativePath(crossSections)?QFileInfo(path).dir().absoluteFilePath(crossSections):crossSections;
 auto geo=section(root,"geometry");if(!geo.isNull())out["geometryXml"]=xml(geo);
 auto plots=section(root,"plots");if(!plots.isNull())out["plotsXml"]=xml(plots);
 auto settings=section(root,"settings");if(!settings.isNull())out["settingsXml"]=xml(settings);
 return out;
}
QString XmlImport::geometry(const QString& path){auto result=read(path);if(!result.contains("geometryXml"))throw std::runtime_error("需要 geometry.xml 或 model.xml");return result["geometryXml"].toString();}
QString XmlImport::resolveFiles(const QString& text,const QString& baseDirectory){if(text.toUpper().contains("<!DOCTYPE")||text.toUpper().contains("<!ENTITY"))throw std::runtime_error("XML不接受DTD或实体");QDomDocument d;if(!d.setContent(text))throw std::runtime_error("XML格式错误");std::function<void(QDomElement)> walk=[&](QDomElement e){for(QString attr:{"file","filename","library"})if(e.tagName()!="plot"&&e.hasAttribute(attr)&&QDir::isRelativePath(e.attribute(attr)))e.setAttribute(attr,QDir(baseDirectory).absoluteFilePath(e.attribute(attr)));for(auto c=e.firstChildElement();!c.isNull();c=c.nextSiblingElement()){if(e.tagName()!="plot"&&(c.tagName()=="filename"||c.tagName()=="weight_windows_file")&&QDir::isRelativePath(c.text())){auto path=QDir(baseDirectory).absoluteFilePath(c.text());while(!c.firstChild().isNull())c.removeChild(c.firstChild());c.appendChild(d.createTextNode(path));}else walk(c);}};walk(d.documentElement());return d.toString(2);}
