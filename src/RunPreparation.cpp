#include "NativeRuntime.h"
#include "CadModel.h"
#include "CadRunExport.h"
#include "RunFiles.h"
#include <QDomDocument>
#include <Standard_Failure.hxx>
#include <cstdio>

namespace {
void save(const QString& path,const QJsonObject& o){
    auto bytes=QJsonDocument(o).toJson(QJsonDocument::Compact);QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        throw std::runtime_error(("无法写入 "+path).toStdString());
}
using Progress=std::function<void(QString,int,int)>;

// The GUI polls this file on Windows and can briefly prevent an atomic rename.
// Progress reporting must not abort the work it describes.
void writeStatus(const QString& path,const QJsonObject& status){
    for(int attempt=0;attempt<6;++attempt){
        try{save(path,status);return;}
        catch(const std::exception& e){
            if(attempt==5){std::fprintf(stderr,"%s\n",e.what());return;}
            QThread::msleep(25*(attempt+1));
        }
    }
}

bool useMatchingCadSnapshot(QJsonObject& cfg,const QDir& dir,const QJsonObject& binding,Progress progress){
    if(cfg["cadExportFormat"]!="dagmc_h5m")return false;
    const auto options=binding["exportOptions"].toObject();
    for(const auto key:{"world","worldCenter","worldAuto","dagmcMinSize","dagmcMaxSize","cadExportFormat"})
        if(!options.contains(key)||cfg.value(key)!=options.value(key))return false;
    progress("校验当前 CAD 与输运网格",0,0);
    const auto rows=cfg["bodies"].toArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    int verified=0;
    for(const auto v:rows){
        const auto r=v.toObject();
        if(r["brep"].toString().isEmpty()||r["preview"].toBool())
            throw std::runtime_error("当前 CAD 缺少完整实体，无法复用已核验的输运几何");
        const QJsonArray record{r["id"],r["cellId"],r["material"],r["role"].toString(),
                                r["preview"].toBool(),r["placement"],r["brep"]};
        hash.addData(QJsonDocument(record).toJson(QJsonDocument::Compact));
        hash.addData(QByteArrayLiteral("\n"));
        progress("核验 CAD 实体与材料",++verified,rows.size());
    }
    const QString digest=QString::fromLatin1(hash.result().toHex());
    if(rows.isEmpty()||!binding["cadSha256"].toArray().contains(digest))
        return false;
    QFile wrapper(binding["geometryFile"].toString());
    if(!wrapper.open(QIODevice::ReadOnly))throw std::runtime_error("无法读取已核验的 CAD 输运边界文件");
    const auto bytes=wrapper.readAll();
    if(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()!=binding["geometrySha256"].toString().toLatin1())
        throw std::runtime_error("CAD 输运边界文件的 SHA-256 不匹配");
    QDomDocument xml;
    if(!xml.setContent(bytes))throw std::runtime_error("CAD 输运边界 XML 无效");
    const auto universes=xml.elementsByTagName("dagmc_universe");
    if(universes.size()!=1)throw std::runtime_error("已核验的 CAD 输运边界需要一个 DAGMC 宇宙");
    auto universe=universes.at(0).toElement();
    auto mesh=QFileInfo(wrapper).absoluteDir().absoluteFilePath(universe.attribute("filename"));
    universe.setAttribute("filename",mesh);
    const auto checks=binding["interferenceCheck"].toObject();
    if(!checks["passed"].toBool()||checks["solidCount"].toInt()!=rows.size())
        throw std::runtime_error("已绑定的 CAD 干涉报告与实体数不符");
    save(dir.filePath("interference-report.json"),checks);
    cfg["interferenceCheck"]=checks;
    cfg["geometryMode"]="xml";
    cfg["geometryXml"]=xml.toString();
    cfg["bodies"]=QJsonArray{};
    cfg["cadAssembly"]=QJsonArray{};
    cfg["cadSnapshotUsed"]=QJsonObject{{"cadSha256",digest},{"meshFile",mesh},
        {"meshSha256",binding["meshSha256"]},{"solidCount",rows.size()}};
    return true;
}

void prepareCad(QJsonObject& cfg,const QDir& dir,Progress progress){
    cfg.remove("cadSnapshotUsed");
    cfg.remove("geometryXml");
    cfg.remove("h5m");
    const auto report=cfg.value("cadConversionReport").toObject();
    if(report.contains("validatedSnapshot")){
        if(useMatchingCadSnapshot(cfg,dir,report["validatedSnapshot"].toObject(),progress))return;
        progress("按当前 CAD 实体和导出选项重新检查并转换几何",0,0);
    }
    cfg.remove("cadConversionReport");
    const auto format=cfg["cadExportFormat"].toString("openmc_xml");
    auto rows=cfg["bodies"].toArray();QVector<CadBody> scene;
    for(int i=0;i<rows.size();++i){
        auto row=rows[i].toObject();
        auto failure=[&](const QString& reason){
            return CadConversionFailure({{"format",format},{"error",reason},{"failedBodies",QJsonArray{cadFailedBody(row,reason)}}});
        };
        if(row["preview"].toBool())throw failure("有界预览不能作为完整输运几何");
        if(row["role"]=="profile")continue;
        progress("读取 CAD 实体",i+1,rows.size());
        CadBody body;body.data=row;
        try{body.shape=CadModel::fromBrep(row["brep"].toString());}
        catch(const Standard_Failure& error){throw failure(QString::fromUtf8(error.GetMessageString()));}
        catch(const std::exception& error){throw failure(QString::fromUtf8(error.what()));}
        scene<<body;
    }
    auto checks=CadModel::interference(scene,progress,true);
    save(dir.filePath("interference-report.json"),checks);
    if(!checks["overlaps"].toArray().isEmpty()){
        const auto pair=checks["overlaps"].toArray().first().toObject();
        throw CadConversionFailure({{"format","CAD 干涉检查"},{"failedBodies",CadModel::overlapBodies(checks)},
            {"error","已确认几何干涉："+CadModel::overlapDescription(pair)+"。详见 interference-report.json"}});
    }
    cfg["interferenceCheck"]=checks;
    QTemporaryDir tmp;if(!tmp.isValid())throw std::runtime_error("无法创建 STEP 中间目录");
    auto dest=dir.filePath("cad_geometry");if(!QDir().mkpath(dest))throw std::runtime_error("无法创建几何输出目录");
    QJsonArray parts;for(const auto& body:scene){
        auto path=tmp.filePath(QString("body_%1.step").arg(parts.size()+1));
        progress("写入 STEP 中间几何",parts.size()+1,scene.size());
        writeCadBodyStep(body.shape,path,body.data,format);auto row=body.data;row.remove("brep");row.remove("csg");
        row["step"]=path;parts.append(row);
    }
    const bool dagmc=format=="dagmc_h5m";
    auto python=cfg[dagmc?"dagmcPython":"freecad"].toString();
    if(python.endsWith("pythonw.exe",Qt::CaseInsensitive))python.replace(python.size()-11,11,"python.exe");
    for(const QString name:{"cad_export.py","dagmc_adapter.py"})
        if(!QFile::copy(":/scripts/"+name,tmp.filePath(name)))throw std::runtime_error("无法准备 CAD 转换器");
    auto req=tmp.filePath("request.json"),reportPath=tmp.filePath("conversion-report.json");
    save(req,{{"format",format},{"output",dest},{"bodies",parts},{"materials",cfg["materials"]},
              {"minMeshSize",cfg["dagmcMinSize"].toVariant().toDouble()},{"maxMeshSize",cfg["dagmcMaxSize"].toVariant().toDouble()},
              {"vendor",studioResourcePath("tools/cadpython")}});
    progress(dagmc?"cad_to_dagmc 转换几何":"GEOUNED 转换几何",0,0);
    QProcess converter;converter.setProcessEnvironment(cadConverterEnvironment(python,format));
    converter.setWorkingDirectory(tmp.path());converter.setProcessChannelMode(QProcess::MergedChannels);
    converter.setStandardOutputFile(dir.filePath("cad-conversion.log"));
    converter.start(python,{tmp.filePath("cad_export.py"),req,reportPath});
    if(!converter.waitForStarted())throw CadConversionFailure({{"format",format},{"error","无法启动 CAD 转换环境 "+python+"  "+converter.errorString()}});
    converter.waitForFinished(-1);QFile file(reportPath);QJsonObject result;
    if(file.open(QIODevice::ReadOnly))result=QJsonDocument::fromJson(file.readAll()).object();
    if(converter.exitStatus()!=QProcess::NormalExit||converter.exitCode()!=0||result["state"]!="exported"){
        result["format"]=format;result["state"]="failed";
        result["error"]="CAD 转换失败："+result["error"].toString("转换器未生成有效报告")+"  详见 cad-conversion.log";
        save(QDir(dest).filePath("conversion-report.json"),result);
        throw CadConversionFailure(result);
    }
    save(QDir(dest).filePath("conversion-report.json"),result);
    cfg["cadConversionReport"]=result;
    if(dagmc){cfg["geometryMode"]="dagmc";cfg["h5m"]=QDir(dest).filePath("geometry.h5m");}
    else{
        QHash<QString,QJsonValue> expressions;
        for(auto v:result["bodies"].toArray()){auto r=v.toObject();expressions[r["id"].toString()]=r["csg"];}
        for(int i=0;i<rows.size();++i){auto row=rows[i].toObject();if(row["role"]=="profile")continue;
            row["csg"]=expressions.value(row["id"].toString());if(!row["csg"].isObject())throw std::runtime_error("转换结果缺少实体的 CSG 表达式");
            rows[i]=row;
        }
        cfg["bodies"]=rows;
    }
}
}

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);configureStudioOcctResources();if(app.arguments().size()!=2)return 2;
    QDir dir(app.arguments().at(1));if(!dir.mkpath("."))return 2;
    auto statusPath=dir.filePath("engine-status.json");
    try{
        QElapsedTimer last;QString phase;
        auto progress=[&](QString label,int done,int total){
            if(label==phase && last.isValid()&&last.elapsed()<250 && done!=total)return;
            phase=label;last.start();
            writeStatus(statusPath,{{"state","preparing"},{"phase",label},{"completed",done},{"total",total},{"pid",app.applicationPid()}});
        };
        progress("接收工程快照",0,0);
        QFile input;if(!input.open(stdin,QIODevice::ReadOnly))throw std::runtime_error("无法读取工程快照");
        QJsonParseError err;auto request=QJsonDocument::fromJson(input.readAll(),&err).object();
        if(err.error!=QJsonParseError::NoError||!request["config"].isObject())throw std::runtime_error("工程快照不完整");
        auto cfg=request["config"].toObject();
        if(request["standalone"].toBool()){
            prepareToolPaths(cfg);save(dir.filePath("project.json"),cfg);
            exportDrivers(dir,request["task"]=="source-capabilities"||cfg["sourceResultTools"].toObject()["sourceMode"]=="plasmaMesh");
        }else{
            const bool nativeCad=cfg["geometryMode"]=="csg";
            if(nativeCad&&!cfg.value("dagmcMaterialOverrides").toObject().isEmpty()){
                const auto error=restoreCadVolumeMaterials(cfg);
                if(!error.isEmpty())throw std::runtime_error(error.toStdString());
            }
            const auto editableCad=cfg;
            if(nativeCad)prepareCad(cfg,dir,progress);
            else cfg["interferenceCheck"]=QJsonObject{{"state","runtime_geometry_check_required"}};
            progress("复制工程依赖并生成运行文件",0,0);
            const bool keepEditable=nativeCad&&cfg["geometryMode"]!="csg";
            writeRunFiles(dir.absolutePath(),cfg,progress,keepEditable?editableCad:QJsonObject{},request["task"].toString());
        }
        progress("工程准备完成",1,1);return 0;
    }catch(const CadConversionFailure& e){
        writeStatus(statusPath,{{"state","failed"},{"error",QString::fromUtf8(e.what())},{"cadFailure",e.report}});
    }catch(const Standard_Failure& e){
        writeStatus(statusPath,{{"state","failed"},{"error",QString::fromUtf8(e.GetMessageString())}});
    }catch(const std::exception& e){
        writeStatus(statusPath,{{"state","failed"},{"error",QString::fromUtf8(e.what())}});
    }
    return 1;
}
