#pragma once
#include "NativeRuntime.h"
#include <TopoDS_Shape.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <sstream>
class CadConversionFailure : public std::runtime_error {
public:
 explicit CadConversionFailure(const QJsonObject& result)
     : std::runtime_error(result.value("error").toString().toStdString()), report(result) {}
 QJsonObject report;
};
inline QJsonObject cadFailedBody(const QJsonObject& body,const QString& reason){
 return {{"id",body["id"]},{"cellId",body["cellId"]},{"label",body["label"]},
         {"state","failed"},{"reason",reason},{"advice","双击定位对应实体"}};
}
inline void writeBodyStep(const TopoDS_Shape& shape,const QString& path){
STEPControl_Writer writer;if(writer.Transfer(shape,STEPControl_AsIs)!=IFSelect_RetDone)throw std::runtime_error("STEP中间文件转换失败");std::ostringstream stream;if(writer.WriteStream(stream)!=IFSelect_RetDone)throw std::runtime_error("STEP中间文件写入失败");auto text=stream.str();QSaveFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(text.data(),text.size())!=qint64(text.size())||!f.commit())throw std::runtime_error("STEP写入失败");
}
inline void writeCadBodyStep(const TopoDS_Shape& shape,const QString& path,const QJsonObject& body,const QString& format){
 QString reason;
 try{writeBodyStep(shape,path);return;}
 catch(const Standard_Failure& error){reason=QString::fromUtf8(error.GetMessageString());}
 catch(const std::exception& error){reason=QString::fromUtf8(error.what());}
 throw CadConversionFailure({{"error",reason},{"format",format},{"failedBodies",QJsonArray{cadFailedBody(body,reason)}}});
}

