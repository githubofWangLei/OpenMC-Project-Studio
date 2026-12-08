#include "NativeRuntime.h"
#include "CadModel.h"
#include "ConversionProbe.h"
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <cstdio>
#include <sstream>
#include <cmath>

namespace {
void progress(QString stage,int percent){
 auto line=QJsonDocument(QJsonObject{{"event","progress"},{"stage",stage},{"percent",percent}}).toJson(QJsonDocument::Compact)+'\n';
 fwrite(line.constData(),1,line.size(),stdout);fflush(stdout);
}
void writeResult(const QString& path,const QJsonObject& result){
 QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))throw std::runtime_error("Cannot create import result");
 auto bytes=QJsonDocument(result).toJson(QJsonDocument::Compact);if(file.write(bytes)!=bytes.size()||!file.commit())throw std::runtime_error("Cannot save import result");
}
}
int main(int argc,char** argv){
 QCoreApplication app(argc,argv);configureStudioOcctResources();auto args=app.arguments();if(args.size()!=3)return 2;
 QElapsedTimer elapsed;elapsed.start();QJsonObject result{{"protocol",1},{"ok",false}};
 try{
  QFile request(args[1]);if(!request.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read import request");
  auto input=QJsonDocument::fromJson(request.readAll()).object();result["nonce"]=input["nonce"];
  if(input["operation"]=="conversion_preflight"){result["report"]=prepareConversionProbe(input,progress);result["ok"]=true;writeResult(args[2],result);return 0;}
  QString path=input["path"].toString();int firstId=input["firstId"].toInt(1);QVector<CadBody> bodies;QJsonArray assembly;
  auto suffix=QFileInfo(path).suffix().toLower();
  if(suffix=="step"||suffix=="stp")bodies=CadModel::readStep(path,firstId,progress,&assembly);
  else if(suffix=="brep"){
   progress("读取 BRep 文件",-1);QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("BRep文件无法读取");auto bytes=file.readAll();std::istringstream stream(std::string(bytes.constData(),bytes.size()));TopoDS_Shape shape;BRep_Builder builder;BRepTools::Read(shape,stream,builder);if(shape.IsNull())throw std::runtime_error("BRep读取失败");
   bodies.append({{{"id","CAD_"+QUuid::createUuid().toString(QUuid::Id128)},{"cellId",firstId},{"label",QFileInfo(path).completeBaseName()},{"material",0},{"visible",true}},shape});
  }else throw std::runtime_error("Unsupported native CAD format");
  progress("分配零件显示颜色",55);CadModel::assignDisplayColors(bodies);
  QJsonArray rows,emptyParts,invalidParts,meshWarnings;int index=0;
  for(const auto& body:bodies){
   progress(QString("检查几何并准备显示网格 %1 / %2：%3").arg(++index).arg(bodies.size()).arg(body.data["label"].toString()),55+index*35/qMax(1,int(bodies.size())));
   auto box=CadModel::bounds(body);if(box.isEmpty()){
    emptyParts.append(QJsonObject{{"label",body.data["label"]},{"assemblyPath",body.data["assemblyPath"]},{"reason","空或无有限边界的几何，未加入实体列表"}});continue;
   }
   for(auto v:box)if(!std::isfinite(v.toDouble()))throw std::runtime_error("几何边界包含非有限坐标");
   auto row=CadModel::describe(body);if(!row["valid"].toBool())invalidParts.append(QJsonObject{{"label",row["label"]},{"cellId",row["cellId"]}});
   BRepMesh_IncrementalMesh mesh(body.shape,.001,true,.5,false);if(!mesh.IsDone())throw std::runtime_error(("显示网格生成失败："+row["label"].toString()).toStdString());
   int faceIndex=0;QJsonArray missingFaces;for(TopExp_Explorer face(body.shape,TopAbs_FACE);face.More();face.Next()){++faceIndex;TopLoc_Location loc;if(BRep_Tool::Triangulation(TopoDS::Face(face.Current()),loc).IsNull())missingFaces.append(faceIndex);}
   if(!missingFaces.isEmpty()){row["displayWarning"]="部分面未生成显示网格；原始BRep已保留，这些面只能显示边界";row["unmeshedFaces"]=missingFaces;meshWarnings.append(QJsonObject{{"label",row["label"]},{"cellId",row["cellId"]},{"faces",missingFaces},{"meshStatus",mesh.GetStatusFlags()}});}
   row["displayBrep"]=CadModel::toBrep(body.shape,true);rows.append(row);
  }
  if(rows.isEmpty())throw std::runtime_error("文件没有可显示的有限几何；当前工程保持不变");
  result["ok"]=true;result["bodies"]=rows;result["assembly"]=assembly;result["report"]=QJsonObject{{"source",QFileInfo(path).absoluteFilePath()},{"sourceBytes",QFileInfo(path).size()},{"kernel","OpenCASCADE 7.9.3"},{"loadedParts",rows.size()},{"emptyParts",emptyParts},{"invalidParts",invalidParts},{"meshWarnings",meshWarnings},{"workerElapsedMs",elapsed.elapsed()},{"completedAt",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
  progress("保存导入结果",92);writeResult(args[2],result);progress("几何解析完成",95);return 0;
 }catch(const Standard_Failure& e){result["error"]=QString::fromUtf8(e.GetMessageString());}
 catch(const std::exception& e){result["error"]=QString::fromUtf8(e.what());}
 catch(...){result["error"]="未知 CAD 内核异常";}
 try{writeResult(args[2],result);}catch(...){ }return 1;
}
