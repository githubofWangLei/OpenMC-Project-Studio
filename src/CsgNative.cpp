#include "CadModel.h"
#include <QtXml>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <gp_Quaternion.hxx>
#include <gp_GTrsf.hxx>
#include <cmath>
namespace {
QString text(const QDomElement& e,QString key,QString fallback={}){return e.hasAttribute(key)?e.attribute(key):e.firstChildElement(key).isNull()?fallback:e.firstChildElement(key).text().trimmed();}
QVector<double> numbers(QString s){QVector<double> a;for(auto token:s.split(QRegularExpression("\\s+"),Qt::SkipEmptyParts)){bool ok;double d=token.toDouble(&ok);if(!ok||!std::isfinite(d))throw std::runtime_error("CSG系数无效");a.append(d);}return a;}
TopoDS_Shape op(const TopoDS_Shape& a,const TopoDS_Shape& b,QString kind){if(a.IsNull()||b.IsNull())throw std::runtime_error("CSG存在空形状");if(kind=="and")return BRepAlgoAPI_Common(a,b).Shape();if(kind=="or")return BRepAlgoAPI_Fuse(a,b).Shape();return BRepAlgoAPI_Cut(a,b).Shape();}
TopoDS_Shape placed(TopoDS_Shape s,gp_Trsf t){return BRepBuilderAPI_Transform(s,t,true).Shape();}
struct Surface {QString kind;QVector<double> c;};
struct Domain {
 double radius;TopoDS_Shape box;QMap<int,Surface> surfaces;QMap<int,TopoDS_Shape> cache;
 explicit Domain(double r):radius(r),box(BRepPrimAPI_MakeBox(gp_Pnt(-r,-r,-r),2*r,2*r,2*r).Shape()){}
 TopoDS_Shape negative(int id){
  if(cache.contains(id))return cache[id];if(!surfaces.contains(id))throw std::runtime_error("区域引用不存在的曲面");auto s=surfaces[id];auto c=s.c;auto k=s.kind;int count=k=="plane"?4:k.endsWith("-plane")?1:k=="sphere"||k.endsWith("-cone")?4:k.endsWith("-cylinder")?3:k.endsWith("-torus")?6:k=="quadric"?10:-1;if(c.size()!=count)throw std::runtime_error("曲面系数数量错误或类型不支持");double M=4*radius;TopoDS_Shape shape;bool inverse=false;
  if(k=="plane"||k.endsWith("-plane")){
   gp_Vec n;double d;if(k=="plane"){if(c.size()!=4)throw std::runtime_error("平面系数数量错误");n=gp_Vec(c[0],c[1],c[2]);d=c[3]*10;}else{int axis=QString("xyz").indexOf(k[0]);n=gp_Vec(axis==0,axis==1,axis==2);d=c[0]*10;}double norm=n.Magnitude();if(norm<1e-14)throw std::runtime_error("退化平面");gp_Vec p=n*(d/(norm*norm));M+=2*p.Magnitude();shape=BRepPrimAPI_MakeBox(gp_Pnt(-M,-M,-M),2*M,2*M,M).Shape();gp_Trsf t;t.SetRotation(gp_Quaternion(gp_Vec(0,0,1),n));t.SetTranslationPart(p);shape=placed(shape,t);
  }else if(k=="sphere")shape=BRepPrimAPI_MakeSphere(gp_Pnt(c[0]*10,c[1]*10,c[2]*10),c[3]*10).Shape();
  else if(k.endsWith("-cylinder")){int axis=QString("xyz").indexOf(k[0]);double pos[3]={0,0,0};int j=0;for(int i=0;i<3;++i)if(i!=axis)pos[i]=c[j++]*10;gp_Dir dir(axis==0,axis==1,axis==2);gp_Pnt start(pos[0],pos[1],pos[2]);M+=2*gp_Vec(gp_Pnt(),start).Magnitude();start.Translate(gp_Vec(dir)*(-M));shape=BRepPrimAPI_MakeCylinder(gp_Ax2(start,dir),c[2]*10,2*M).Shape();}
  else if(k.endsWith("-cone")){int axis=QString("xyz").indexOf(k[0]);gp_Pnt center(c[0]*10,c[1]*10,c[2]*10);M+=2*gp_Vec(gp_Pnt(),center).Magnitude();gp_Dir dir(axis==0,axis==1,axis==2);shape=op(BRepPrimAPI_MakeCone(gp_Ax2(center,dir),0,M*std::sqrt(c[3]),M).Shape(),BRepPrimAPI_MakeCone(gp_Ax2(center,dir.Reversed()),0,M*std::sqrt(c[3]),M).Shape(),"or");}
  else if(k.endsWith("-torus")){shape=BRepPrimAPI_MakeTorus(c[3]*10,c[5]*10).Shape();if(std::abs(c[4]-c[5])>1e-12){gp_GTrsf scale;scale.SetVectorialPart(gp_Mat(1,0,0,0,1,0,0,0,c[4]/c[5]));shape=BRepBuilderAPI_GTransform(shape,scale,true).Shape();}int a=QString("xyz").indexOf(k[0]);gp_Trsf t;t.SetRotation(gp_Quaternion(gp_Vec(0,0,1),gp_Vec(a==0,a==1,a==2)));t.SetTranslationPart(gp_Vec(c[0]*10,c[1]*10,c[2]*10));shape=placed(shape,t);}
  else if(k=="quadric"){
   if(c.size()!=10)throw std::runtime_error("二次曲面需要10个系数");math_Matrix A(1,3,1,3);A(1,1)=c[0];A(2,2)=c[1];A(3,3)=c[2];A(1,2)=A(2,1)=c[3]/2;A(2,3)=A(3,2)=c[4]/2;A(1,3)=A(3,1)=c[5]/2;math_Jacobi eigen(A);if(!eigen.IsDone())throw std::runtime_error("二次曲面分解失败");auto values=eigen.Values();auto vectors=eigen.Vectors();double g[3]{},centerLocal[3]{},constant=c[9],tol=1e-10*std::max({std::abs(c[0]),std::abs(c[1]),std::abs(c[2]),1e-8});QList<int> pos,neg,zero;
   for(int i=0;i<3;++i){for(int j=0;j<3;++j)g[i]+=vectors(j+1,i+1)*c[6+j]/2;if(std::abs(values(i+1))<tol)zero<<i;else {centerLocal[i]=-g[i]/values(i+1);constant-=g[i]*g[i]/values(i+1);(values(i+1)>0?pos:neg)<<i;}}
   gp_XYZ center;for(int i=0;i<3;++i)for(int j=0;j<3;++j)center.SetCoord(i+1,center.Coord(i+1)+vectors(i+1,j+1)*centerLocal[j]*10);M+=2*center.Modulus();gp_Mat linear;bool done=false;
   auto column=[&](int target,int source,double scale){linear.SetCol(target+1,gp_XYZ(vectors(1,source+1),vectors(2,source+1),vectors(3,source+1))*scale);};
   if(pos.size()==3||neg.size()==3){inverse=neg.size()==3;double sign=inverse?-1:1;if(constant*sign>=0)throw std::runtime_error("空或退化椭球区域");for(int i=0;i<3;++i)column(i,i,std::sqrt(-constant/values(i+1))*10);shape=BRepPrimAPI_MakeSphere(1).Shape();done=true;}
   else if(zero.size()==1&&(pos.size()==2||neg.size()==2)){if(std::abs(g[zero[0]])>tol)throw std::runtime_error("抛物型二次曲面尚不支持CAD预览");auto axes=pos.size()==2?pos:neg;inverse=neg.size()==2;if((inverse?-1:1)*constant>=0)throw std::runtime_error("退化柱面");column(0,axes[0],std::sqrt(-constant/values(axes[0]+1))*10);column(1,axes[1],std::sqrt(-constant/values(axes[1]+1))*10);column(2,zero[0],1);shape=BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0,0,-M),gp_Dir(0,0,1)),1,2*M).Shape();done=true;}
   else if((pos.size()==2||neg.size()==2)&&std::abs(constant)<1e-7){auto axes=pos.size()==2?pos:neg;int axis=pos.size()==1?pos[0]:neg[0];inverse=neg.size()==2;column(0,axes[0],std::sqrt(std::abs(values(axis+1)/values(axes[0]+1))));column(1,axes[1],std::sqrt(std::abs(values(axis+1)/values(axes[1]+1))));column(2,axis,1);shape=op(BRepPrimAPI_MakeCone(0,M,M).Shape(),BRepPrimAPI_MakeCone(gp_Ax2(gp_Pnt(),gp_Dir(0,0,-1)),0,M,M).Shape(),"or");done=true;}
   if(!done)throw std::runtime_error("此一般二次曲面尚无CAD重建器，输运XML保留");gp_GTrsf t;t.SetVectorialPart(linear);t.SetTranslationPart(center);shape=BRepBuilderAPI_GTransform(shape,t,true).Shape();
  }else throw std::runtime_error(("不支持的曲面："+k).toStdString());
  shape=inverse?op(box,shape,"cut"):op(box,shape,"and");cache[id]=shape;return shape;
 }
 TopoDS_Shape parse(QString expression){
  QString compact=expression;compact.remove(QRegularExpression("\\s+"));QRegularExpression rx("[+-]?\\d+|[()|~]");QStringList tokens;auto it=rx.globalMatch(expression);while(it.hasNext())tokens<<it.next().captured();if(tokens.join("")!=compact)throw std::runtime_error("区域表达式含非法符号");int at=0;
  std::function<TopoDS_Shape()> atom,intersection,unite;
  atom=[&](){if(at>=tokens.size())throw std::runtime_error("区域表达式缺少操作数");QString token=tokens[at++];if(token=="~")return op(box,atom(),"cut");if(token=="("){auto shape=unite();if(at>=tokens.size()||tokens[at++]!=")")throw std::runtime_error("区域缺少右括号");return shape;}bool ok;int id=token.toInt(&ok);if(!ok||id==0)throw std::runtime_error("区域曲面编号无效");auto s=negative(std::abs(id));return id<0?s:op(box,s,"cut");};
  intersection=[&](){auto shape=atom();while(at<tokens.size()&&tokens[at]!=")"&&tokens[at]!="|")shape=op(shape,atom(),"and");return shape;};unite=[&](){auto shape=intersection();while(at<tokens.size()&&tokens[at]=="|"){++at;shape=op(shape,intersection(),"or");}return shape;};if(tokens.isEmpty())return box;auto result=unite();if(at!=tokens.size())throw std::runtime_error("区域存在多余符号");return result;
 }
};
gp_Trsf xmlTransform(const QDomElement& e){auto r=numbers(text(e,"rotation","0 0 0"));auto t=numbers(text(e,"translation","0 0 0"));if(t.size()!=3)throw std::runtime_error("translation需要三个数");gp_Trsf out;
 if(r.size()==9)out.SetValues(r[0],r[1],r[2],0,r[3],r[4],r[5],0,r[6],r[7],r[8],0);
 else if(r.size()==3){double a=-r[0]*M_PI/180,b=-r[1]*M_PI/180,c=-r[2]*M_PI/180;out.SetValues(std::cos(c)*std::cos(b),std::cos(c)*std::sin(b)*std::sin(a)-std::cos(a)*std::sin(c),std::sin(c)*std::sin(a)+std::cos(c)*std::cos(a)*std::sin(b),0,std::cos(b)*std::sin(c),std::cos(c)*std::cos(a)+std::sin(c)*std::sin(b)*std::sin(a),std::cos(a)*std::sin(c)*std::sin(b)-std::cos(c)*std::sin(a),0,-std::sin(b),std::cos(b)*std::sin(a),std::cos(b)*std::cos(a),0);}else throw std::runtime_error("rotation需要3或9个数");out.Invert();out.SetTranslationPart(gp_Vec(t[0]*10,t[1]*10,t[2]*10));return out;
}
}
TopoDS_Shape CadModel::fromCsg(const QJsonObject& n,double radiusMM){
 QString kind=n["kind"].toString();TopoDS_Shape s;if(kind=="GEOUNED"){Domain d(radiusMM);for(auto v:n["surfaces"].toArray()){auto o=v.toObject();d.surfaces[o["id"].toString().toInt()]={o["type"].toString(),numbers(o["coeffs"].toString())};}for(auto v:n["regions"].toArray())s=s.IsNull()?d.parse(v.toString()):op(s,d.parse(v.toString()),"or");}
 else if(kind.startsWith("Part::")&&n.contains("dimensions")){QJsonArray dims;for(auto v:n["dimensions"].toArray())dims.append(v.toDouble()*10);s=primitive(kind.mid(6),dims,{0,0,0});}
 else {auto children=n["children"].toArray();if(children.isEmpty())throw std::runtime_error("缺少CSG定义");s=fromCsg(children[0].toObject(),radiusMM);for(int i=1;i<children.size();++i)s=op(s,fromCsg(children[i].toObject(),radiusMM),kind=="Part::Cut"?"cut":kind=="Part::Common"?"and":"or");}
 auto q=n["rotation"].toArray(),p=n["position"].toArray();gp_Trsf t;if(q.size()==4)t.SetRotation(gp_Quaternion(q[0].toDouble(),q[1].toDouble(),q[2].toDouble(),q[3].toDouble()));if(p.size()==3)t.SetTranslationPart(gp_Vec(p[0].toDouble()*10,p[1].toDouble()*10,p[2].toDouble()*10));return placed(s,t);
}
QVector<CadBody> CadModel::fromXml(const QString& xml,double radiusCM,int limit,QJsonObject& report,bool editable){
 if(xml.toUpper().contains("<!DOCTYPE")||xml.toUpper().contains("<!ENTITY"))throw std::runtime_error("XML不接受DTD/实体");QDomDocument document;if(!document.setContent(xml))throw std::runtime_error("几何XML格式无效");auto root=document.documentElement();if(root.tagName()=="model")root=root.firstChildElement("geometry");if(root.tagName()!="geometry")throw std::runtime_error("缺少geometry节点");
 double R=qMax(10.,radiusCM*10);QMap<int,Surface> surfaces;QMap<int,QList<QDomElement>> universes;QSet<int> filled,all;QJsonArray issues;
 for(auto e=root.firstChildElement("surface");!e.isNull();e=e.nextSiblingElement("surface")){auto coeff=numbers(text(e,"coeffs"));QString kind=text(e,"type");surfaces[text(e,"id").toInt()]={kind,coeff};if(kind=="sphere"&&coeff.size()==4)R=qMax(R,(std::max({std::abs(coeff[0]),std::abs(coeff[1]),std::abs(coeff[2])})+coeff[3])*11);else if(kind.endsWith("plane")){double v=kind=="plane"?coeff.value(3):coeff.value(0);R=qMax(R,std::abs(v)*12+10);}}
 for(auto e=root.firstChildElement("cell");!e.isNull();e=e.nextSiblingElement("cell")){int u=text(e,"universe","0").toInt();universes[u]<<e;all.insert(u);if(e.hasAttribute("fill")||!e.firstChildElement("fill").isNull())filled.insert(text(e,"fill").toInt());for(double v:numbers(text(e,"translation","0 0 0")))R+=std::abs(v)*10;}
 auto roots=all-filled;if(roots.size()!=1)throw std::runtime_error("根Universe不唯一");R=qMin(R,1e8);Domain domain(R);domain.surfaces=surfaces;QVector<CadBody> result;QSet<int> ancestors;QVector<gp_Trsf> clipTransforms;
 std::function<void(int,gp_Trsf,TopoDS_Shape,QStringList,QJsonArray,QJsonArray,int)> visit=[&](int u,gp_Trsf transform,TopoDS_Shape parent,QStringList assembly,QJsonArray cellPath,QJsonArray uPath,int depth){if(depth>128||ancestors.contains(u))throw std::runtime_error("Universe循环或层级过深");if(!universes.contains(u)){issues.append(QString("Universe/晶格 %1 暂未重建，原XML保留").arg(u));return;}ancestors.insert(u);clipTransforms.append(transform);uPath.append(u);assembly<<"U "+QString::number(u);
  for(auto e:universes[u]){int id=text(e,"id").toInt();auto path=cellPath;path.append(id);QString expr=text(e,"region");try{auto region=placed(domain.parse(expr),transform);if(!parent.IsNull())region=op(region,parent,"and");if(e.hasAttribute("fill")||!e.firstChildElement("fill").isNull()){auto child=transform*xmlTransform(e);visit(text(e,"fill").toInt(),child,region,assembly+QStringList{"Cell "+QString::number(id)},path,uPath,depth+1);continue;}auto mat=text(e,"material","void");if(mat=="void")continue;if(mat.contains(' '))throw std::runtime_error("分布材料暂不支持CAD实例赋材");if(result.size()>=limit){issues.append("达到显示实例上限；输运仍保留完整XML");break;}if(region.IsNull())throw std::runtime_error("区域为空");if(editable){if(!BRepCheck_Analyzer(region).IsValid())throw std::runtime_error("重建实体无效");for(auto frame:clipTransforms){auto local=placed(region,frame.Inverted());auto box=CadModel::bounds(local);if(box.size()!=6)throw std::runtime_error("重建区域没有实体");for(int axis=0;axis<3;++axis)if(box[axis].toDouble()<=-R+1e-4||box[axis+3].toDouble()>=R-1e-4)throw std::runtime_error("区域触及人工裁剪边界，不能作为完整可编辑实体导入");}}CadBody body;body.shape=region;QStringList p;for(auto value:path)p<<QString::number(value.toInt());QJsonArray m;for(int r=1;r<=3;++r)for(int c=1;c<=3;++c)m.append(transform.Value(r,c));auto t=transform.TranslationPart();body.data={{"id","Cell_"+p.join("_")},{"cellId",id},{"label",text(e,"name",QString("Cell %1").arg(id))},{"material",mat.toInt()},{"preview",!editable},{"sourceFormat","openmc_xml"},{"originalCellId",id},{"visible",true},{"cadColor","#7da9c7"},{"universe",u},{"universePath",uPath},{"assemblyPath",QJsonArray::fromStringList(assembly)},{"assemblyKeys",QJsonArray::fromStringList(assembly)},{"instancePath",p.join('/')},{"expression",expr},{"placement",QJsonObject{{"position_mm",QJsonArray{t.X(),t.Y(),t.Z()}},{"rotation",m}}}};result.append(body);}catch(const Standard_Failure& error){issues.append(QString("Cell %1: %2").arg(id).arg(error.GetMessageString()));}catch(const std::exception& error){issues.append(QString("Cell %1: %2").arg(id).arg(error.what()));}}
  ancestors.remove(u);clipTransforms.removeLast();
 };visit(*roots.begin(),gp_Trsf(),TopoDS_Shape(),{}, {},{},0);report={{"issues",issues},{"displayed",result.size()},{"boundedPreview",!editable},{"editable",editable},{"preview_radius_cm",R/10},{"kernel","OpenCASCADE 7.9.3"}};return result;
}
