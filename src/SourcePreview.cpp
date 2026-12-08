#include "StudioLanguage.h"
#include "SourcePreview.h"
#include <QDomDocument>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <Standard_Failure.hxx>
#include <cmath>
#include <optional>

namespace {
constexpr double tau=6.283185307179586;
struct Range {double low,high;};
void require(bool valid){if(!valid)throw std::invalid_argument(uiText("空间分布没有可确定的有限形状"));}
double number(const QJsonValue& value){require(value.isDouble()&&std::isfinite(value.toDouble()));return value.toDouble();}
gp_XYZ xyz(QJsonArray a){require(a.size()==3);return {number(a[0]),number(a[1]),number(a[2])};}
bool close(double a,double b){return std::abs(a-b)<1e-8;}

Range support(QJsonObject d){
 const auto type=d["type"].toString();
 if(type=="uniform"||type=="powerlaw"){
  auto a=number(d["a"]),b=number(d["b"]);require(b>a);return {a,b};
 }
 if(type=="discrete"){
  const auto x=d["x"].toArray(),p=d["p"].toArray();require(x.size()==p.size());
  std::optional<double> position;
  for(int i=0;i<x.size();++i)if(number(p[i])>0){
   double v=number(x[i]);require(!position||*position==v);position=v;
  }
  require(position.has_value());return {*position,*position};
 }
 throw std::invalid_argument(uiText("该分布无法表示为连续的有限区间"));
}
TopoDS_Shape rectangle(gp_Pnt a,gp_Pnt b,gp_Pnt c,gp_Pnt d){
 BRepBuilderAPI_MakePolygon outline;for(auto p:{a,b,c,d})outline.Add(p);outline.Close();
 return BRepBuilderAPI_MakeFace(outline.Wire()).Face();
}
TopoDS_Shape cartesian(gp_XYZ lo,gp_XYZ hi){
 lo.Multiply(10);hi.Multiply(10);QVector<int> axes;
 for(int i=1;i<=3;++i){require(hi.Coord(i)>=lo.Coord(i));if(hi.Coord(i)>lo.Coord(i))axes.append(i);}
 if(axes.isEmpty())return BRepBuilderAPI_MakeVertex(gp_Pnt(lo)).Vertex();
 if(axes.size()==1)return BRepBuilderAPI_MakeEdge(gp_Pnt(lo),gp_Pnt(hi)).Edge();
 if(axes.size()==3)return BRepPrimAPI_MakeBox(gp_Pnt(lo),gp_Pnt(hi)).Shape();
 auto a=lo,b=lo;a.SetCoord(axes[0],hi.Coord(axes[0]));b.SetCoord(axes[1],hi.Coord(axes[1]));
 return rectangle(gp_Pnt(lo),gp_Pnt(a),gp_Pnt(hi),gp_Pnt(b));
}
TopoDS_Shape geometry(const QJsonObject& s){
 auto type=s["type"].toString();
 if(type=="point")return BRepBuilderAPI_MakeVertex(gp_Pnt(xyz(s["xyz"].toArray())*10)).Vertex();
 if(type=="box"||type=="fission")return cartesian(xyz(s["lower_left"].toArray()),xyz(s["upper_right"].toArray()));
 if(type=="cartesian"){
  auto x=support(s["x"].toObject()),y=support(s["y"].toObject()),z=support(s["z"].toObject());
  return cartesian({x.low,y.low,z.low},{x.high,y.high,z.high});
 }
 require(type=="cylindrical"||type=="spherical");
 const auto origin=s.contains("origin")?xyz(s["origin"].toArray())*10:gp_XYZ(0,0,0);
 const auto r=support(s["r"].toObject()),phi=support(s["phi"].toObject());
 require(r.low>=0&&r.high>0&&close(phi.high-phi.low,tau));
 if(type=="spherical"){
  const auto mu=support(s["cos_theta"].toObject());require(close(mu.low,-1)&&close(mu.high,1));
  BRepPrimAPI_MakeSphere outer(gp_Pnt(origin),10*r.high);
  if(r.low==r.high)return outer.Shell();
  if(r.low==0)return outer.Shape();
  return BRepAlgoAPI_Cut(outer.Shape(),BRepPrimAPI_MakeSphere(gp_Pnt(origin),10*r.low).Shape()).Shape();
 }
 const auto z=support(s["z"].toObject());
 gp_Dir axis(s.contains("z_dir")?xyz(s["z_dir"].toArray()):gp_XYZ(0,0,1));
 gp_Ax2 frame(gp_Pnt(origin),axis);
 if(s.contains("r_dir"))frame.SetXDirection(gp_Dir(xyz(s["r_dir"].toArray())));
 auto p=[&](double radius,double height){return gp_Pnt(origin+10*(frame.XDirection().XYZ()*radius+axis.XYZ()*height));};
 const auto a=p(r.low,z.low),b=p(r.high,z.low),c=p(r.high,z.high),d=p(r.low,z.high);
 TopoDS_Shape section;
 if(r.low==r.high && z.low==z.high)section=BRepBuilderAPI_MakeVertex(a).Vertex();
 else if(r.low==r.high)section=BRepBuilderAPI_MakeEdge(a,d).Edge();
 else if(z.low==z.high)section=BRepBuilderAPI_MakeEdge(a,b).Edge();
 else section=rectangle(a,b,c,d);
 return BRepPrimAPI_MakeRevol(section,frame.Axis()).Shape();
}

QString field(const QDomElement& node,const QString& key){
 return node.hasAttribute(key)?node.attribute(key):node.firstChildElement(key).text();
}
QJsonArray values(const QString& text){
 QJsonArray a;
 for(const auto& token:text.split(QRegularExpression("\\s+"),Qt::SkipEmptyParts)){
  bool ok=false;double v=token.toDouble(&ok);require(ok&&std::isfinite(v));a.append(v);
 }
 return a;
}
QJsonObject xmlSpace(const QDomElement& space){
 auto kind=field(space,"type");QJsonObject out{{"type",kind}};
 auto p=values(field(space,"parameters"));
 if(kind=="point")out["xyz"]=p;
 if(kind=="box"||kind=="fission"){
  require(p.size()==6);out["lower_left"]=QJsonArray{p[0],p[1],p[2]};out["upper_right"]=QJsonArray{p[3],p[4],p[5]};
 }
 for(const auto key:{"origin","z_dir","r_dir"})if(!field(space,key).isEmpty())out[key]=values(field(space,key));
 for(const auto key:{"x","y","z","r","phi","cos_theta"}){
  const auto node=space.firstChildElement(key);if(node.isNull())continue;
  const auto type=field(node,"type");const auto params=values(field(node,"parameters"));
  QJsonObject dist{{"type",type}};
  if(type=="discrete"){
   require(params.size()%2==0);QJsonArray x,prob;
   for(int i=0;i<params.size()/2;++i){x.append(params[i]);prob.append(params[i+params.size()/2]);}
   dist["x"]=x;dist["p"]=prob;
  }else if(params.size()>=2){dist["a"]=params[0];dist["b"]=params[1];}
  out[key]=dist;
 }
 return out;
}
QVector<double> angleSamples(QJsonObject distribution,int count){
 if(distribution["type"]=="discrete"){
  QVector<double> result;
  auto x=distribution["x"].toArray(),p=distribution["p"].toArray();require(x.size()==p.size());
  for(int i=0;i<x.size();++i)if(number(p[i])>0)result<<number(x[i]);
  if(result.size()>count){
   QVector<double> subset;for(int i=0;i<count;++i)subset<<result[i*(result.size()-1)/(count-1)];
   return subset;
  }
  require(!result.isEmpty());return result;
 }
 require(distribution["type"]=="uniform");auto range=support(distribution);QVector<double> result;
 for(int i=0;i<count;++i)result<<range.low+(range.high-range.low)*(i+.5)/count;
 return result;
}
QString readDirections(SourceGraphic& graphic,const QJsonObject& angle){
 const QString kind=angle["type"].toString("isotropic");
 if(kind=="isotropic"){
  graphic.directions={gp::DX(),gp::DX().Reversed(),gp::DY(),gp::DY().Reversed(),gp::DZ(),gp::DZ().Reversed()};
  return uiText("各向同性，六向箭头示意");
 }
 const bool mono=kind=="monodirectional";
 require(mono||kind=="mu-phi"||kind=="polar_azimuthal");
 const gp_Dir axis(angle.contains("reference_uvw")?xyz(angle["reference_uvw"].toArray()):(mono?gp::DX():gp::DZ()).XYZ());
 if(mono){graphic.directions={axis};return QString(uiText("单向发射 (%1, %2, %3)")).arg(axis.X(),0,'g',4).arg(axis.Y(),0,'g',4).arg(axis.Z(),0,'g',4);}
 gp_XYZ basis=angle.contains("reference_vwu")?xyz(angle["reference_vwu"].toArray()):(std::abs(axis.X())>.9?gp::DY():gp::DX()).XYZ();
 const gp_Dir azimuth(basis-axis.XYZ()*basis.Dot(axis.XYZ()));
 const auto lateral=axis.Crossed(azimuth);
 auto uniform=[](double a,double b){return QJsonObject{{"type","uniform"},{"a",a},{"b",b}};};
 auto mus=angleSamples(angle["mu"].toObject(uniform(-1,1)),2);
 auto phis=angleSamples(angle["phi"].toObject(uniform(0,tau)),4);
 QVector<gp_Dir> rays;
 for(double mu:mus){
  require(mu>=-1&&mu<=1);
  for(double phi:phis){
   const double radial=std::sqrt(1-mu*mu);
   const gp_Dir ray(axis.XYZ()*mu+(azimuth.XYZ()*std::cos(phi)+lateral.XYZ()*std::sin(phi))*radial);
   if(std::none_of(rays.begin(),rays.end(),[&](auto other){return ray.IsEqual(other,1e-7);}))rays<<ray;
  }
 }
 graphic.directions=rays;return uiText("极角 / 方位角分布，箭头示意分布内的方向");
}
QJsonObject xmlAngle(const QDomElement& angle){
 if(angle.isNull())return {};
 QJsonObject result{{"type",field(angle,"type")}};
 for(auto key:{"reference_uvw","reference_vwu"})if(!field(angle,key).isEmpty())result[key]=values(field(angle,key));
 for(auto key:{"mu","phi"}){
  auto node=angle.firstChildElement(key);if(node.isNull())continue;
  auto type=field(node,"type");auto params=values(field(node,"parameters"));QJsonObject dist{{"type",type}};
  if(type=="uniform"&&params.size()==2){dist["a"]=params[0];dist["b"]=params[1];}
  if(type=="discrete"&&params.size()%2==0){
   QJsonArray x,p;for(int i=0;i<params.size()/2;++i){x<<params[i];p<<params[i+params.size()/2];}
   dist["x"]=x;dist["p"]=p;
  }
  result[key]=dist;
 }
 return result;
}

}

SourcePreview buildSourcePreview(const QJsonArray& sources){
 SourcePreview preview;
 for(int row=0;row<sources.size();++row){
  int ordinal=-1;
  const auto item=sources[row].toObject();const auto name=item["name"].toString(uiText("粒子源"));
  auto add=[&](const QString& type,const QJsonObject& space,const QJsonObject& angle,bool constrained){
   if(type!="independent"){
    preview.notes<<name+" · "+type+uiText("，没有显式空间分布");return;
   }
   try{
    auto shape=space.isEmpty()?BRepBuilderAPI_MakeVertex(gp::Origin()).Shape():geometry(space);require(!shape.IsNull());SourceGraphic graphic{name,shape,{},row,ordinal};
    try{preview.notes<<name+" · "+readDirections(graphic,angle);}
    catch(const std::exception&){preview.notes<<name+uiText(" · 角分布无法绘制方向箭头");}
    catch(const Standard_Failure&){preview.notes<<name+uiText(" · 方向轴无效");}
    preview.graphics.append(graphic);
    if(constrained||space["type"]=="fission")preview.notes<<name+uiText(" · 显示采样范围，接受条件由输运内核判断");
   }catch(const std::exception&){preview.notes<<name+uiText(" · 此空间分布尚无几何预览");}
   catch(const Standard_Failure&){preview.notes<<name+uiText(" · 源几何尺寸无效");}
  };
  if(!item.contains("xml")){add(item["type"].toString("independent"),item["space"].toObject(),item["angle"].toObject(),!item["constraints"].toObject().isEmpty());continue;}
  auto xml=item["xml"].toString();QDomDocument doc;
  if(xml.contains("<!DOCTYPE",Qt::CaseInsensitive)||!doc.setContent(xml)){preview.notes<<name+uiText(" · 源 XML 无效");continue;}
  auto root=doc.documentElement();if(root.tagName()=="model")root=root.firstChildElement("settings");
  auto node=root.tagName()=="source"?root:root.firstChildElement("source");
  for(;!node.isNull();node=node.nextSiblingElement("source")){
   ++ordinal;const auto kind=node.attribute("type",node.hasAttribute("library")?"compiled":node.hasAttribute("file")?"file":"independent");
   const auto space=node.firstChildElement("space");
   QJsonObject angle;
   try{angle=xmlAngle(node.firstChildElement("angle"));}catch(const std::exception&){angle={{"type","invalid"}};}
   try{add(kind,space.isNull()?QJsonObject{}:xmlSpace(space),angle,!node.firstChildElement("constraints").isNull()||!field(node,"domain_ids").isEmpty());}
   catch(const std::exception&){preview.notes<<name+uiText(" · 源 XML 空间参数无效");}
  }
 }
 return preview;
}
