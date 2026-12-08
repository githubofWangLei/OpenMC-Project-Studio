#include "ConversionProbe.h"
#include "CadModel.h"
#include "CadRunExport.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <TopExp_Explorer.hxx>
#include <Standard_Failure.hxx>
#include <cmath>

QJsonObject prepareConversionProbe(const QJsonObject& request,std::function<void(QString,int)> progress){
 QJsonArray results;auto bodies=request["bodies"].toArray();QString format=request["format"].toString("openmc_xml");QDir stage(request["stage"].toString());if(!stage.mkpath("."))throw std::runtime_error("无法创建检查临时目录");int index=0;
 for(auto value:bodies){auto row=value.toObject();row.remove("displayBrep");row.remove("csg");auto encoded=row.take("brep").toString();row["geometryHash"]=QString::fromLatin1(QCryptographicHash::hash(encoded.toLatin1(),QCryptographicHash::Sha256).toHex());row["state"]="pending";row["reason"]="基础检查通过，尚未实际试转";row["advice"]="点击实际试转，由所选转换器验证";
  progress(QString("检查 %1 / %2：%3").arg(++index).arg(bodies.size()).arg(row["label"].toString()),index*95/qMax(1,int(bodies.size())));
  try{
   if(row["role"]=="profile"){row["state"]="excluded";row["reason"]="构造轮廓不参与输运导出";row["advice"]="如需参与输运，请先拉伸为实体";results.append(row);continue;}
   if(row["preview"].toBool())throw std::runtime_error("有界显示预览不能用作完整输运几何");auto shape=CadModel::fromBrep(encoded);
   QStringList warnings;
   try{
    int solids=0,faces=0;QJsonArray nonanalytic;
    for(TopExp_Explorer e(shape,TopAbs_SOLID);e.More();e.Next())++solids;
    row["solids"]=solids;if(!solids)warnings<<"未识别到封闭实体";
    row["valid"]=BRepCheck_Analyzer(shape).IsValid();if(!row["valid"].toBool())warnings<<"OpenCASCADE 报告拓扑异常";
    GProp_GProps volume;BRepGProp::VolumeProperties(shape,volume);
    if(!std::isfinite(volume.Mass())||volume.Mass()<=1e-9)warnings<<"实体有向体积非正、过小或无效";
    for(TopExp_Explorer e(shape,TopAbs_FACE);e.More();e.Next()){
     ++faces;auto type=BRepAdaptor_Surface(TopoDS::Face(e.Current())).GetType();
     if(type!=GeomAbs_Plane&&type!=GeomAbs_Cylinder&&type!=GeomAbs_Cone&&type!=GeomAbs_Sphere&&type!=GeomAbs_Torus)nonanalytic.append(faces);
    }
    row["nonanalyticFaces"]=nonanalytic;if(!nonanalytic.isEmpty()&&format!="dagmc_h5m")warnings<<"含非解析曲面";
   }catch(const Standard_Failure& error){warnings<<QString::fromUtf8(error.GetMessageString());}
   if(!warnings.isEmpty()){
    row["preflightWarnings"]=QJsonArray::fromStringList(warnings);row["reason"]=warnings.join("，")+"；可实际试转";
    row["advice"]="按所选路线实际试转，查看转换器结果";
   }
   if(request["trial"].toBool()){
    auto path=stage.filePath(QString("body_%1.step").arg(index));writeBodyStep(shape,path);row["step"]=path;
   }
  }catch(const Standard_Failure& error){row["state"]="blocked";row["reason"]=QString::fromUtf8(error.GetMessageString());row["advice"]="检查完整 CAD 输入和 STEP 中间文件";}
  catch(const std::exception& error){row["state"]="blocked";row["reason"]=QString::fromUtf8(error.what());row["advice"]="检查完整 CAD 输入和 STEP 中间文件";}
  results.append(row);
 }
 return {{"state","preflight"},{"format",format},{"bodies",results},{"scope","per-body"},{"note","基础检查不等于实际转换通过；整体干涉、材料和输运验证仍需单独完成"}};
}
