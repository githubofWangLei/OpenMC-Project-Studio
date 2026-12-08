#include <array>
#include <algorithm>
#include "CadModel.h"
#include <STEPCAFControl_Reader.hxx>
#include <StepData_StepModel.hxx>
#include <STEPConstruct_Tool.hxx>
#include <StepRepr_NextAssemblyUsageOccurrence.hxx>
#include <StepBasic_ProductDefinition.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <StepBasic_Product.hxx>
#include <TCollection_HAsciiString.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <TDocStd_Document.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDF_Tool.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <GProp_GProps.hxx>
#include <Bnd_Box.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <TopExp_Explorer.hxx>
#include <Interface_Static.hxx>
#include <Quantity_Color.hxx>
#include <sstream>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <cmath>
#include <BRepAlgoAPI_Common.hxx>
#include <Standard_Failure.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepLib.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
namespace {
QString labelName(const TDF_Label& l){Handle(TDataStd_Name) name;if(!l.FindAttribute(TDataStd_Name::GetID(),name))return "Part";auto text=name->Get();return QString::fromUtf16(reinterpret_cast<const char16_t*>(text.ToExtString()),text.Length());}
QString key(const TDF_Label& l){TCollection_AsciiString text;TDF_Tool::Entry(l,text);return QString::fromLatin1(text.ToCString());}
}
QString CadModel::toBrep(const TopoDS_Shape& shape,bool withTriangles){std::ostringstream stream;BRepTools::Write(shape,stream,withTriangles,withTriangles,TopTools_FormatVersion_CURRENT);auto s=stream.str();return QString::fromLatin1(qCompress(QByteArray(s.data(),int(s.size())),6).toBase64());}
TopoDS_Shape CadModel::fromBrep(const QString& encoded){auto bytes=qUncompress(QByteArray::fromBase64(encoded.toLatin1()));if(bytes.isEmpty())throw std::runtime_error("BRep数据为空或损坏");std::istringstream stream(std::string(bytes.constData(),bytes.size()));TopoDS_Shape shape;BRep_Builder builder;BRepTools::Read(shape,stream,builder);if(shape.IsNull())throw std::runtime_error("无法读取BRep");return shape;}
QJsonArray CadModel::bounds(const TopoDS_Shape& shape,double scale){if(shape.IsNull())return {};Bnd_Box b;BRepBndLib::AddOptimal(shape,b,false,false);if(b.IsVoid()||b.IsOpen())return {};double x,y,z,X,Y,Z;b.Get(x,y,z,X,Y,Z);return {x*scale,y*scale,z*scale,X*scale,Y*scale,Z*scale};}
QJsonArray CadModel::bounds(const CadBody& body,double scale){if(body.boundedShape.IsNull()||!body.boundedShape.IsEqual(body.shape)){body.cachedBounds=bounds(body.shape);body.boundedShape=body.shape;}auto result=body.cachedBounds;if(scale!=1.)for(int i=0;i<result.size();++i)result[i]=result[i].toDouble()*scale;return result;}
QJsonObject CadModel::placement(const TopoDS_Shape& shape){auto t=shape.Location().Transformation();auto v=t.TranslationPart();QJsonArray matrix;for(int r=1;r<=3;++r)for(int c=1;c<=3;++c)matrix.append(t.Value(r,c));return {{"position_mm",QJsonArray{v.X(),v.Y(),v.Z()}},{"rotation",matrix}};}
void CadModel::primeDescription(CadBody& body,const QJsonObject& description){
 body.geometryDescription={};for(auto key:{"bounds","volume_cm3","area_cm2","centerOfMass_mm","solids","faces","edges","valid"})body.geometryDescription[key]=description.value(key);
 body.describedShape=body.shape;body.serializedBrep=description.value("brep").toString();
 body.cachedBounds=description.value("bounds").toArray();for(int i=0;i<body.cachedBounds.size();++i)body.cachedBounds[i]=body.cachedBounds[i].toDouble()*10.;body.boundedShape=body.shape;
}
QJsonObject CadModel::describe(const CadBody& body,bool withBrep){
 if(body.geometryDescription.isEmpty()||!body.describedShape.IsEqual(body.shape)){
  QJsonObject geometry;GProp_GProps volume,area;BRepGProp::VolumeProperties(body.shape,volume);BRepGProp::SurfaceProperties(body.shape,area);auto p=volume.CentreOfMass();geometry["bounds"]=bounds(body,.1);geometry["volume_cm3"]=std::abs(volume.Mass())/1000.;geometry["area_cm2"]=area.Mass()/100.;geometry["centerOfMass_mm"]=QJsonArray{p.X(),p.Y(),p.Z()};int solids=0,faces=0,edges=0;for(TopExp_Explorer e(body.shape,TopAbs_SOLID);e.More();e.Next())++solids;for(TopExp_Explorer e(body.shape,TopAbs_FACE);e.More();e.Next())++faces;for(TopExp_Explorer e(body.shape,TopAbs_EDGE);e.More();e.Next())++edges;geometry["solids"]=solids;geometry["faces"]=faces;geometry["edges"]=edges;geometry["valid"]=BRepCheck_Analyzer(body.shape).IsValid();body.geometryDescription=geometry;body.describedShape=body.shape;body.serializedBrep.clear();
 }
 auto result=body.data;for(auto it=body.geometryDescription.begin();it!=body.geometryDescription.end();++it)result[it.key()]=it.value();if(!result.contains("placement"))result["placement"]=placement(body.shape);
 if(withBrep){if(body.serializedBrep.isEmpty())body.serializedBrep=toBrep(body.shape);result["brep"]=body.serializedBrep;}return result;
}
TopoDS_Shape CadModel::primitive(const QString& type,const QJsonArray& dims,const QJsonArray& position){int count=type=="Sphere"?1:type=="Cylinder"?2:3;if(dims.size()!=count||position.size()!=3)throw std::runtime_error("基本体尺寸或位置数量错误");gp_Pnt p(position[0].toDouble(),position[1].toDouble(),position[2].toDouble());auto a=[&](int i){double x=dims[i].toDouble();if(!std::isfinite(x)||x<0)throw std::runtime_error("尺寸无效");return x;};if(type=="Box")return BRepPrimAPI_MakeBox(p,a(0),a(1),a(2)).Shape();if(type=="Sphere")return BRepPrimAPI_MakeSphere(p,a(0)).Shape();if(type=="Cylinder")return BRepPrimAPI_MakeCylinder(gp_Ax2(p,gp_Dir(0,0,1)),a(0),a(1)).Shape();if(type=="Cone")return BRepPrimAPI_MakeCone(gp_Ax2(p,gp_Dir(0,0,1)),a(0),a(1),a(2)).Shape();throw std::runtime_error("未知基本体");}
QVector<CadBody> CadModel::readStep(const QString& path,int firstId,std::function<void(QString,int)> progress,QJsonArray* assembly){
 class Progress:public Message_ProgressIndicator{public:std::function<void(QString,int)> callback;int previous=-1;void Show(const Message_ProgressScope&,const Standard_Boolean force)override{int value=qBound(0,int(GetPosition()*55),55);if(callback&&(force||value!=previous)){previous=value;callback("OpenCASCADE 转换 STEP 拓扑",value);}}};
 Handle(Progress) indicator=new Progress;indicator->callback=progress;if(progress)progress("读取 STEP 文件",-1);
 Handle(TDocStd_Document) doc=new TDocStd_Document("BinXCAF");STEPCAFControl_Reader reader;Interface_Static::SetCVal("xstep.cascade.unit","MM");reader.SetNameMode(true);reader.SetColorMode(true);QFile step(path);if(!step.open(QIODevice::ReadOnly))throw std::runtime_error("STEP文件无法读取");auto bytes=step.readAll();std::istringstream stream(std::string(bytes.constData(),bytes.size()));if(reader.ReadStream("import.step",stream)!=IFSelect_RetDone||!reader.Transfer(doc,indicator->Start()))throw std::runtime_error("STEP读取失败");auto tool=XCAFDoc_DocumentTool::ShapeTool(doc->Main());auto colors=XCAFDoc_DocumentTool::ColorTool(doc->Main());TDF_LabelSequence roots;tool->GetFreeShapes(roots);QVector<CadBody> result;QString importId=QUuid::createUuid().toString(QUuid::Id128);QJsonArray nodes;
 QMap<QString,QString> instanceNames;QMap<QString,int> instanceOrder;auto stepModel=reader.Reader().StepModel();STEPConstruct_Tool construct(reader.Reader().WS());
 for(int i=1;i<=stepModel->NbEntities();++i){auto usage=Handle(StepRepr_NextAssemblyUsageOccurrence)::DownCast(stepModel->Value(i));if(usage.IsNull())continue;auto label=STEPCAFControl_Reader::FindInstance(usage,tool,construct,reader.GetShapeLabelMap());if(label.IsNull())continue;auto text=usage->Name();if((text.IsNull()||text->IsEmpty())&&usage->HasDescription())text=usage->Description();if(text.IsNull()||text->IsEmpty()){auto definition=usage->RelatedProductDefinition();if(!definition.IsNull()&&!definition->Formation().IsNull()&&!definition->Formation()->OfProduct().IsNull())text=definition->Formation()->OfProduct()->Name();}if(!text.IsNull()&&!text->IsEmpty())instanceNames[key(label)]=QString::fromUtf8(text->ToCString());instanceOrder[key(label)]=i;}
 auto occurrenceName=[&](const TDF_Label& label,const TDF_Label& target){if(instanceNames.contains(key(label)))return instanceNames.value(key(label));auto name=labelName(label);if(name.isEmpty()||name.startsWith("=>"))name=labelName(target);return name.isEmpty()?QString("未命名零件"):name;};
 std::function<void(TDF_Label,TopLoc_Location,QStringList,QStringList,QString,int)> visit=[&](TDF_Label label,TopLoc_Location parent,QStringList labels,QStringList keys,QString parentNode,int depth){
  if(depth>128)throw std::runtime_error("装配层级超过128");TDF_Label target=label;bool reference=tool->IsReference(label);if(reference)tool->GetReferredShape(label,target);auto name=occurrenceName(label,target);auto occurrence=key(label);auto nodeId=(parentNode.isEmpty()?importId:parentNode)+"/"+occurrence;auto local=tool->GetLocation(label);auto loc=parent*local;bool isAssembly=tool->IsAssembly(target);auto shape=tool->GetShape(target);
  if(!isAssembly&&!shape.IsNull())shape.Location(parent*(reference?local:TopLoc_Location())*shape.Location());
  TopoDS_Shape locationShape;BRep_Builder builder;TopoDS_Compound marker;builder.MakeCompound(marker);locationShape=marker;locationShape.Location(loc);
  int nodeIndex=nodes.size();nodes.append(QJsonObject{{"id",nodeId},{"parent",parentNode},{"name",name},{"kind",isAssembly?"assembly":"part"},{"occurrenceLabel",occurrence},{"definitionLabel",key(target)},{"sourceOrder",nodeIndex},{"stepEntity",instanceOrder.value(occurrence,0)},{"importId",importId},{"source",QFileInfo(path).fileName()},{"placement",placement(locationShape)}});
  if(isAssembly){TDF_LabelSequence children;tool->GetComponents(target,children,false);for(int i=1;i<=children.Length();++i)visit(children.Value(i),loc,labels+QStringList{name},keys+QStringList{occurrence},nodeId,depth+1);return;}
  if(shape.IsNull()){auto node=nodes[nodeIndex].toObject();node["empty"]=true;nodes[nodeIndex]=node;return;}
  Quantity_Color color;QColor qcolor("#7da9c7");bool sourceColor=colors->GetColor(label,XCAFDoc_ColorSurf,color)||colors->GetColor(label,XCAFDoc_ColorGen,color)||colors->GetColor(target,XCAFDoc_ColorSurf,color)||colors->GetColor(target,XCAFDoc_ColorGen,color);if(sourceColor)qcolor=QColor::fromRgbF(color.Red(),color.Green(),color.Blue());QJsonArray bodyIds;
  QVector<TopoDS_Shape> solids;for(TopExp_Explorer e(shape,TopAbs_SOLID);e.More();e.Next())solids.append(e.Current());if(solids.isEmpty())solids.append(shape);
  for(int i=0;i<solids.size();++i){int id=firstId+result.size();CadBody body;body.shape=solids[i];body.data={{"id","CAD_"+importId+"_"+QString::number(id)},{"cellId",id},{"label",solids.size()>1?name+QString(" / 实体 %1").arg(i+1):name},{"productName",name},{"material",0},{"cadColor",qcolor.name()},{"sourceColorDefined",sourceColor},{"visible",true},{"assemblyPath",QJsonArray::fromStringList(labels)},{"assemblyKeys",QJsonArray::fromStringList(keys)},{"assemblyNode",nodeId},{"sourceOrder",nodeIndex},{"solidIndex",i+1},{"source",QFileInfo(path).fileName()},{"importId",importId},{"placement",placement(shape)}};bodyIds.append(body.data["id"]);result.append(body);}
  auto node=nodes[nodeIndex].toObject();node["bodyIds"]=bodyIds;nodes[nodeIndex]=node;
 };
 for(int i=1;i<=roots.Length();++i)visit(roots.Value(i),TopLoc_Location(),{},{},{},0);
 if(assembly)*assembly=nodes;if(result.isEmpty())throw std::runtime_error("STEP没有可显示的几何体");return result;
}

QString CadModel::overlapDescription(const QJsonObject& pair){
 return QString("栅元 %1（%2）与栅元 %3（%4）重叠 %5 cm³")
     .arg(pair["firstCell"].toInt()).arg(pair["firstName"].toString())
     .arg(pair["secondCell"].toInt()).arg(pair["secondName"].toString())
     .arg(pair["overlap_cm3"].toDouble(),0,'g',9);
}

QJsonArray CadModel::overlapBodies(const QJsonObject& check){
 QJsonArray rows;
 QHash<QString,int> indices;
 for(const auto item:check["overlaps"].toArray()){
  const auto pair=item.toObject();
  const auto reason=overlapDescription(pair);
  for(const QString side:{"first","second"}){
   const auto id=pair[side].toString();
   if(id.isEmpty())continue;
   if(indices.contains(id)){
    const int i=indices.value(id);
    auto row=rows[i].toObject();
    if(!row["reason"].toString().split('\n').contains(reason))row["reason"]=row["reason"].toString()+"\n"+reason;
    rows[i]=row;
   }else{
    indices.insert(id,rows.size());
    rows.append(QJsonObject{{"id",id},{"cellId",pair[side+"Cell"]},{"label",pair[side+"Name"]},
                            {"state","overlap"},{"reason",reason},{"advice","双击定位对应实体"}});
   }
  }
 }
 return rows;
}

// Work in native mm. Hidden bodies remain transport geometry; construction
// profiles do not. Positive-volume intersections are defects, contact is not.
QJsonObject CadModel::interference(const QVector<CadBody>& bodies,std::function<void(QString,int,int)> progress,bool stopOnDefect){
 struct Solid {TopoDS_Shape shape;QJsonObject body;std::array<double,6> box;double volume;int part;};
 QVector<Solid> solids;QJsonArray issues,overlaps;int pairs=0;
 int bodyNumber=0;
 for(const auto& body:bodies){if(progress)progress("检查 CAD 实体拓扑",++bodyNumber,bodies.size());if(body.data["role"]=="profile")continue;
  auto issue=[&](const QString& why){issues.append(QJsonObject{{"id",body.data["id"]},{"cellId",body.data["cellId"]},{"label",body.data["label"]},{"reason",why}});};
  try{
   if(body.shape.IsNull())throw std::runtime_error("缺少可检查的 BRep");
   if(!BRepCheck_Analyzer(body.shape).IsValid())issue("OpenCASCADE 报告拓扑异常");
   int count=0;
   for(TopExp_Explorer it(body.shape,TopAbs_SOLID);it.More();it.Next()){
    ++count;auto solid=it.Current();GProp_GProps props;BRepGProp::VolumeProperties(solid,props);
    double volume=props.Mass();
    if(!std::isfinite(volume)||std::abs(volume)<=1e-9){issue("实体体积过小或无法确定");volume=0.;}
    else if(volume<0.){solid.Reverse();volume=-volume;issue("实体朝向反转，干涉检查采用正向副本");}
    auto box=CadModel::bounds(solid);if(box.size()!=6){issue("无法确定有限实体边界");continue;}
    std::array<double,6> coords;for(int k=0;k<6;++k)coords[k]=box[k].toDouble();
    solids.append({solid,body.data,coords,volume,count});
   }
   if(!count)issue("未识别到实体，无法检查实体交集");
  }catch(const Standard_Failure& e){issue(QString::fromUtf8(e.GetMessageString()));}
  catch(const std::exception& e){issue(QString::fromUtf8(e.what()));}
 }
 std::sort(solids.begin(),solids.end(),[](const Solid& a,const Solid& b){return a.box[0]<b.box[0];});
 auto candidates=[&](auto visit){
  for(int i=0;i<solids.size();++i)for(int j=i+1;j<solids.size();++j){
   const auto& a=solids[i];const auto& b=solids[j];if(a.box[3]<b.box[0]-1e-7)break;
   if(a.box[4]<b.box[1]-1e-7||b.box[4]<a.box[1]-1e-7||a.box[5]<b.box[2]-1e-7||b.box[5]<a.box[2]-1e-7)continue;
   if(!visit(a,b))return;
  }
 };
 int total=0;candidates([&](const Solid&,const Solid&){++total;return true;});
 candidates([&](const Solid& a,const Solid& b){
  if(progress)progress("检查 CAD 干涉候选对",pairs,total);++pairs;
  try{BRepAlgoAPI_Common common(a.shape,b.shape);if(!common.IsDone()||common.HasErrors()||common.Shape().IsNull())throw std::runtime_error("布尔交集计算失败");if(!BRepCheck_Analyzer(common.Shape()).IsValid())throw std::runtime_error("交集结果无效");double volume=0.;
   for(TopExp_Explorer it(common.Shape(),TopAbs_SOLID);it.More();it.Next()){
    GProp_GProps props;BRepGProp::VolumeProperties(it.Current(),props);volume+=std::abs(props.Mass());
   }
   double tolerance=qMax(1e-6,1e-10*qMin(a.volume,b.volume));if(!std::isfinite(volume))throw std::runtime_error("交集体积非有限数");if(volume>tolerance)overlaps.append(QJsonObject{{"first",a.body["id"]},{"second",b.body["id"]},{"firstName",a.body["label"]},{"secondName",b.body["label"]},{"firstCell",a.body["cellId"]},{"secondCell",b.body["cellId"]},{"firstSolid",a.part},{"secondSolid",b.part},{"overlap_cm3",volume/1000.},{"tolerance_mm3",tolerance}});
  }catch(const Standard_Failure& e){issues.append(QJsonObject{{"first",a.body["id"]},{"second",b.body["id"]},{"reason",QString::fromUtf8(e.GetMessageString())}});}catch(const std::exception& e){issues.append(QJsonObject{{"first",a.body["id"]},{"second",b.body["id"]},{"reason",QString::fromUtf8(e.what())}});}
  return !stopOnDefect||overlaps.isEmpty();
 });
 if(solids.isEmpty())issues.append(QJsonObject{{"reason","没有可检查的实体"}});
 return {{"state",!overlaps.isEmpty()?"overlap":issues.isEmpty()?"clear":"inconclusive"},{"passed",issues.isEmpty()&&overlaps.isEmpty()},{"solidCount",solids.size()},{"booleanPairs",pairs},{"overlaps",overlaps},{"issues",issues},{"method","OpenCASCADE solid common volume; touching allowed"},{"absoluteTolerance_mm3",1e-6},{"relativeTolerance",1e-10},{"checkedAt",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
}

TopoDS_Shape CadModel::fromMesh(const QJsonArray& vertices,const QJsonArray& triangles){
 if(vertices.isEmpty()||triangles.isEmpty()||triangles.size()>200000)throw std::runtime_error("面片数据为空或超过编辑上限");QVector<gp_Pnt> points;for(auto v:vertices){auto p=v.toArray();if(p.size()!=3)throw std::runtime_error("顶点需要3个分量");for(auto x:p)if(!std::isfinite(x.toDouble()))throw std::runtime_error("非有限顶点");points.append(gp_Pnt(p[0].toDouble(),p[1].toDouble(),p[2].toDouble()));}
 BRepBuilderAPI_Sewing sewing(1e-6);for(auto v:triangles){auto t=v.toArray();if(t.size()!=3)throw std::runtime_error("需要三角面片");BRepBuilderAPI_MakePolygon polygon;for(auto x:t){int i=x.toInt(-1);if(i<0||i>=points.size())throw std::runtime_error("面片索引错误");polygon.Add(points[i]);}polygon.Close();if(!polygon.IsDone())throw std::runtime_error("退化三角形");BRepBuilderAPI_MakeFace face(polygon.Wire());if(!face.IsDone())throw std::runtime_error("面片建面失败");sewing.Add(face.Face());}sewing.Perform();auto sewn=sewing.SewedShape();BRepBuilderAPI_MakeSolid solid;int count=0;for(TopExp_Explorer it(sewn,TopAbs_SHELL);it.More();it.Next()){auto shell=TopoDS::Shell(it.Current());if(!BRep_Tool::IsClosed(shell))throw std::runtime_error("H5M体积表面不水密，无法转为可编辑实体");solid.Add(shell);++count;}if(!count||!solid.IsDone())throw std::runtime_error("H5M面片无法构造实体");auto shape=solid.Solid();if(!BRepLib::OrientClosedSolid(shape)||!BRepCheck_Analyzer(shape).IsValid())throw std::runtime_error("H5M实体拓扑无效");ShapeUpgrade_UnifySameDomain unify(shape,true,true,false);unify.Build();if(BRepCheck_Analyzer(unify.Shape()).IsValid())return unify.Shape();return shape;
}
