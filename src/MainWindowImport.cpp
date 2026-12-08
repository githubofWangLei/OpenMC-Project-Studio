#include "StudioLanguage.h"
#include "MainWindow.h"
#include "XmlImport.h"
#include "Paths.h"
#include <Standard_Failure.hxx>
#include <QtXml>
QString MainWindow::displayGeometryHash(const QString& xml){
 QDomDocument document;if(!document.setContent(xml))throw std::runtime_error(uiText("CSG XML格式无效"));QByteArray canonical;QXmlStreamWriter writer(&canonical);
 std::function<void(QDomElement)> write=[&](QDomElement element){writer.writeStartElement(element.tagName());QStringList names;auto attributes=element.attributes();for(int i=0;i<attributes.size();++i)names<<attributes.item(i).nodeName();names.sort();for(auto name:names)writer.writeAttribute(name,element.attribute(name));for(auto node=element.firstChild();!node.isNull();node=node.nextSibling()){if(node.isElement())write(node.toElement());else if(node.isText()&&!node.nodeValue().trimmed().isEmpty())writer.writeCharacters(node.nodeValue().simplified());}writer.writeEndElement();};write(document.documentElement());return QString::fromLatin1(QCryptographicHash::hash(canonical,QCryptographicHash::Sha256).toHex());
}
QJsonObject MainWindow::geometryImportWorker(const QString& kind,const QString& path,QTemporaryDir& temporary){
 if(!QStringList{"surface","archive","h5m","py"}.contains(kind))throw std::runtime_error(uiText("未知导入工作进程类型"));
 QString resource=kind=="surface"?"csg_surface_preview.py":kind=="archive"?"archive_import.py":kind=="h5m"?"h5m_import.py":"openmc_geometry_import.py";QFile source(":/scripts/"+resource);if(!source.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("导入脚本资源缺失"));QString script=temporary.filePath(resource),result=temporary.filePath("result.json"),out=temporary.filePath("generated");QFile file(script);if(!file.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法准备导入工作目录"));file.write(source.readAll());file.close();QDir().mkpath(out);
 if(kind=="surface"){QDir().mkpath(temporary.filePath("csg_engine"));for(auto name:QStringList{"core.py","editing.py","scene.py","boundary.py","adaptive.py","audit_empty.py","scene_cache.py"}){QFile original(":/third_party/csg_engine/"+name);QFile copy(temporary.filePath("csg_engine/"+name));if(!original.open(QIODevice::ReadOnly)||!copy.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法准备已有CSG重建引擎"));copy.write(original.readAll());}}
 QStringList args;QString program;bool wsl=kind=="py"&&choices["backend"]->currentText()=="WSL";auto native=[&](QString value){return wsl?toWslPath(value):value;};
 if(wsl){program="wsl.exe";args={"-d",line("distro"),"--",line("python")};}else program=kind!="py"?line("dagmcPython"):line("python");args<<native(script)<<native(QFileInfo(path).absoluteFilePath());if(kind!="h5m")args<<native(out);args<<native(result);
 QProcess process;auto environment=QProcessEnvironment::systemEnvironment();environment.remove("PYTHONHOME");environment.remove("PYTHONPATH");environment.insert("PYTHONIOENCODING","utf-8");if(wsl)environment.insert("WSL_UTF8","1");process.setProcessEnvironment(environment);process.setWorkingDirectory(temporary.path());
 QProgressDialog progress(kind=="surface"?uiText("内置CSG重建引擎正在生成曲面…"):kind=="archive"?uiText("正在索引OpenMC工程包（不执行包内程序）…"):kind=="h5m"?uiText("正在读取DAGMC面片与体积拓扑…"):uiText("正在执行Python建模并提取OpenMC几何…"),uiText("取消"),0,0,this);progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(0);QEventLoop loop;QByteArray stdoutBuffer,stderrBuffer;QTimer timer;timer.setSingleShot(true);bool cancelled=false;connect(&progress,&QProgressDialog::canceled,&loop,[&]{cancelled=true;process.kill();});connect(&timer,&QTimer::timeout,&loop,[&]{cancelled=true;process.kill();});connect(&process,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),&loop,&QEventLoop::quit);connect(&process,&QProcess::errorOccurred,&loop,&QEventLoop::quit);connect(&process,&QProcess::readyReadStandardError,this,[&]{appendProcessOutput(stderrBuffer,process.readAllStandardError());});connect(&process,&QProcess::readyReadStandardOutput,this,[&]{appendProcessOutput(stdoutBuffer,process.readAllStandardOutput());});process.start(program,args);timer.start(kind=="surface"?600000:120000);if(process.state()!=QProcess::NotRunning)loop.exec();appendProcessOutput(stdoutBuffer,process.readAllStandardOutput(),true);appendProcessOutput(stderrBuffer,process.readAllStandardError(),true);timer.stop();QObject::disconnect(&progress,nullptr,&loop,nullptr);progress.close();if(cancelled)throw std::runtime_error(uiText("导入取消或超时；当前几何未改变"));QFile json(result);if(!json.open(QIODevice::ReadOnly))throw std::runtime_error((uiText("导入进程失败：")+process.errorString()).toStdString());auto value=QJsonDocument::fromJson(json.readAll()).object();if(!value["ok"].toBool())throw std::runtime_error(value["error"].toString().toStdString());return value;
}
void MainWindow::chooseGeometryImport(GeometryFilter filter){
 QStringList filters;
 if(filter==GeometryFilter::All)
  filters<<uiText("支持的几何 (*.step *.stp *.brep *.FCStd *.xml *.h5m *.py)")<<"CAD (*.step *.stp *.brep *.FCStd)";
 else if(filter==GeometryFilter::OpenMC)
  filters<<uiText("OpenMC 几何 (*.xml *.h5m *.py)");
 const bool multiple=filter==GeometryFilter::All||filter==GeometryFilter::OpenMC;
 if(multiple||filter==GeometryFilter::Xml)filters<<uiText("OpenMC 几何 XML (*.xml)");
 if(multiple||filter==GeometryFilter::H5m)filters<<"DAGMC H5M (*.h5m)";
 if(multiple||filter==GeometryFilter::Python)filters<<"OpenMC Python (*.py)";
 const auto path=QFileDialog::getOpenFileName(this,filter==GeometryFilter::Python?uiText("导入 OpenMC Python"):uiText("导入几何"),{},filters.join(";;"));
 if(path.isEmpty())return;
 const auto suffix=QFileInfo(path).suffix().toLower();
 if(filter==GeometryFilter::Xml&&suffix!="xml")throw std::runtime_error(uiText("请选择 OpenMC 几何 XML 文件（.xml）"));
 if(filter==GeometryFilter::H5m&&suffix!="h5m")throw std::runtime_error(uiText("请选择 DAGMC H5M 文件（.h5m）"));
 if(filter==GeometryFilter::Python&&suffix!="py")throw std::runtime_error(uiText("请选择 OpenMC Python 文件（.py）"));
 if(suffix=="py"&&QMessageBox::question(this,uiText("执行Python建模代码"),uiText("导入会执行所选文件的Python代码。请仅选择可信文件。标准OpenMC输运入口会被禁用，但此工作进程不是安全沙箱。继续？"))!=QMessageBox::Yes)return;
 importExternalGeometry(path);
}

void MainWindow::importExternalGeometry(const QString& path,bool editable){
 QString suffix=QFileInfo(path).suffix().toLower();if(QStringList{"step","stp","brep","fcstd"}.contains(suffix)){importCad(path);return;}if(!QStringList{"xml","py","h5m"}.contains(suffix))throw std::runtime_error(uiText("不支持的几何文件格式"));
 QTemporaryDir temporary;QJsonObject report,data;QVector<CadBody> imported;QJsonArray incomingMaterials;
 if(suffix=="h5m"){
  report=geometryImportWorker("h5m",path,temporary);int index=1;for(auto value:report["volumes"].toArray()){auto volume=value.toObject();CadBody body;body.shape=CadModel::fromMesh(volume["vertices"].toArray(),volume["triangles"].toArray());auto tag=volume["materialTag"].toString();body.data={{"id",QString("H5M_%1").arg(index)},{"cellId",volume["volumeId"]},{"originalCellId",volume["volumeId"]},{"label",QString(uiText("DAGMC体 %1 · %2")).arg(volume["volumeId"].toInt()).arg(tag)},{"material",0},{"sourceMaterialTag",tag},{"visible",true},{"sourceFormat","h5m"},{"faceted",true},{"source",QFileInfo(path).fileName()},{"assemblyPath",QJsonArray{QFileInfo(path).fileName(),"DAGMC分面实体"}}};if(tag.compare("Vacuum",Qt::CaseInsensitive)!=0&&tag.compare("void",Qt::CaseInsensitive)!=0)body.data["materialUnresolved"]=tag;imported.append(body);++index;}
  report.remove("volumes");report["note"]=uiText("H5M面片已缝合为分面实体，可编辑；不恢复光滑曲面与特征历史。材料标签不含组成/密度，请为未解析材料配置工程材料或明确指定为空区。");
 }else{
  QString xmlPath=path;
  if(suffix=="py"){
   report=geometryImportWorker("py",path,temporary);
   if(report.contains("dagmc")){
    auto mesh=report["dagmc"].toString();
    if(choices["backend"]->currentText()=="WSL")mesh=fromWslPath(mesh,line("distro"));
    importExternalGeometry(mesh);
    auto meshReport=sourceData.value("geometryImportReport").toObject();
    meshReport["dagmc"]=mesh;meshReport["file"]=QFileInfo(path).absoluteFilePath();meshReport["sourceFormat"]="py";
    meshReport["executedPython"]=report.value("executedPython");
    sourceData["geometryImportReport"]=meshReport;
    exportReport->setPlainText(QString(uiText("已导入 Python 模型中的 DAGMC 几何\n可编辑实体 %1 个\n来源  %2")).arg(meshReport["editableBodies"].toInt()).arg(path));
    return;
   }
   xmlPath=temporary.filePath("generated/geometry.xml");
  }
  data=XmlImport::read(xmlPath);if(!data.contains("geometryXml"))throw std::runtime_error(uiText("文件没有OpenMC几何定义"));if(!editable){
   QString materialFile=QFileInfo(xmlPath).dir().filePath("materials.xml");
   auto materialData=data;
   if(!data.contains("materials")&&QFileInfo::exists(materialFile))materialData=XmlImport::read(materialFile);
   const auto xml=data["geometryXml"].toString();
   loadCsgDisplay(xml,xmlPath);
   sourceData["geometryXml"]=xml;
   if(suffix=="xml")sourceData["geometryOriginalFile"]=QFileInfo(path).absoluteFilePath();
   else sourceData.remove("geometryOriginalFile");
   choices["geometryMode"]->setCurrentText("xml");
   if(materialData.contains("materials"))materialPanel->setItems(materialData["materials"].toArray());
   if(materialData.contains("materialsXml"))sourceData["materialsXml"]=materialData["materialsXml"];
   indexCsgGeometry(xml);
   report.remove("geometry"); // The worker's extracted XML lives only during this import.
   report["file"]=QFileInfo(path).absoluteFilePath();report["engine"]="boundary-v3";report["sourceFormat"]=suffix;
   sourceData["geometryImportReport"]=report;refreshInfo();mark();return;
  }QJsonObject reconstruction;imported=CadModel::fromXml(data["geometryXml"].toString(),line("world").toDouble(),line("maxPreviewCells").toInt(),reconstruction,true);report["reconstruction"]=reconstruction;if(!reconstruction["issues"].toArray().isEmpty())throw std::runtime_error((uiText("无法完整重建为可编辑CAD，导入未提交：")+QString(uiText("%1 项重建问题。%2")).arg(reconstruction["issues"].toArray().size()).arg(reconstruction["issues"].toArray().first().toObject()["reason"].toString())).toStdString());if(imported.isEmpty())throw std::runtime_error(uiText("未找到可编辑的非空材料实体"));QString materialsPath=suffix=="py"?temporary.filePath("generated/materials.xml"):QFileInfo(path).dir().filePath("materials.xml");incomingMaterials=data["materials"].toArray();if(incomingMaterials.isEmpty()&&QFileInfo::exists(materialsPath))incomingMaterials=XmlImport::read(materialsPath)["materials"].toArray();for(auto& body:imported){body.data["source"]=QFileInfo(path).fileName();body.data["sourceFormat"]=suffix=="py"?"openmc_py":"openmc_xml";}
 }
 // All topology is validated before replacing or appending to the live model.
 auto materials=materialPanel->items();QSet<int> occupied;for(auto value:materials)occupied.insert(value.toObject()["id"].toInt());QMap<int,int> mapping;for(auto value:incomingMaterials){auto material=value.toObject();int old=material["id"].toInt(),id=old;if(occupied.contains(id)){id=1;while(occupied.contains(id))++id;}occupied.insert(id);mapping[old]=id;material["id"]=id;if(id!=old&&material.contains("xml")){QDomDocument doc;doc.setContent(material["xml"].toString());doc.documentElement().setAttribute("id",id);material["xml"]=doc.toString();}materials.append(material);}
 QJsonArray rows;for(auto body:imported){int old=body.data["material"].toInt();if(mapping.contains(old))body.data["material"]=mapping[old];rows.append(CadModel::describe(body));}
 bool replace=choices["geometryMode"]->currentText()!="csg";if(replace)cad->call({{"command","load"},{"bodies",rows}});else cad->call({{"command","append_import"},{"bodies",rows}});choices["geometryMode"]->setCurrentText("csg");if(sourceData.contains("geometryXml"))sourceData["originalGeometryXml"]=sourceData.take("geometryXml");if(data.contains("geometryXml"))sourceData["originalGeometryXml"]=data["geometryXml"];materialPanel->setItems(materials);report["file"]=QFileInfo(path).absoluteFilePath();report["editableBodies"]=imported.size();report["transportDefinition"]="edited CAD; regenerated on export";sourceData["geometryImportReport"]=report;cadDirty=true;snapshot=cad->snapshot();sync();mark();refreshInfo();exportReport->setPlainText(QString(uiText("几何导入完成\n可编辑实体 %1 个，导入材料 %2 种。\n来源  %3")).arg(imported.size()).arg(incomingMaterials.size()).arg(path));infoTabs->setCurrentWidget(exportReport);appendLog(QString(uiText("已导入 %1 个可编辑实体：%2")).arg(imported.size()).arg(path));
}

void MainWindow::ensureEditableGeometry(bool explicitRequest){
 auto mode=choices["geometryMode"]->currentText();if(mode=="csg")return;if(!explicitRequest&&!cad->csgDisplayData().isEmpty())throw std::runtime_error(uiText("当前为CSG曲面显示。请先使用“几何 → 将当前XML / H5M转为可编辑CAD”，或直接编辑原始CSG XML。"));
 if(mode=="dagmc"){importExternalGeometry(line("h5m"));return;}
 auto original=sourceData["geometryXml"].toString();if(original.isEmpty())throw std::runtime_error(uiText("没有可转换的原始几何"));QTemporaryDir temporary;QFile file(temporary.filePath("geometry.xml"));if(!file.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法暂存原始XML"));file.write(original.toUtf8());file.close();importExternalGeometry(file.fileName(),true);auto report=sourceData["geometryImportReport"].toObject();report["file"]=projectPath.isEmpty()?uiText("当前工程原始XML"):projectPath;sourceData["geometryImportReport"]=report;appendLog(uiText("原始输运定义已保留为来源记录，后续导出使用编辑后的CAD实体重新生成。"));
}

void MainWindow::importArchive(const QString& filename){
 QString path=filename;if(path.isEmpty())path=QFileDialog::getOpenFileName(this,uiText("导入完整OpenMC ZIP"),{},uiText("OpenMC工程包 (*.zip)"));if(path.isEmpty())return;QTemporaryDir temporary;auto report=geometryImportWorker("archive",path,temporary);QString destination=QDir::current().filePath("imported-projects/"+QFileInfo(path).completeBaseName()+"_"+QUuid::createUuid().toString(QUuid::Id128).left(8));QDir().mkpath(destination);QDirIterator files(temporary.filePath("generated"),QDir::Files,QDirIterator::Subdirectories);while(files.hasNext()){auto source=files.next();auto target=QDir(destination).filePath(QDir(temporary.filePath("generated")).relativeFilePath(source));QDir().mkpath(QFileInfo(target).absolutePath());if(!QFile::copy(source,target))throw std::runtime_error(uiText("工程导入文件复制失败"));}report["projectRoot"]=destination;QFile saved(QDir(destination).filePath("project-import-report.json"));if(saved.open(QIODevice::WriteOnly))saved.write(QJsonDocument(report).toJson());if(!importExisting(destination))return;sourceData["archiveImport"]=report;refreshGeometryTree();refreshInfo();const auto index=report["geometryIndex"].toObject();exportReport->setPlainText(QString(uiText("OpenMC 工程已导入\n%1 个栅元 · %2 个曲面\n工程目录  %3")).arg(index["cells"].toArray().size()).arg(index["surfaces"].toArray().size()).arg(destination));infoTabs->setCurrentWidget(exportReport);mark();
}

void MainWindow::buildCsgDisplay(bool force){
 if(choices["geometryMode"]->currentText()!="xml"||sourceData["geometryXml"].toString().isEmpty())return;
 loadCsgDisplay(sourceData["geometryXml"].toString(),sourceData.value("geometryOriginalFile").toString(),force);
}
void MainWindow::loadCsgDisplay(const QString& xml,const QString& sourceFile,bool force){
 auto hash=displayGeometryHash(xml);bool valid=false;int resolution=line("csgSurfaceResolution").toInt(&valid);if(!valid||resolution<16||resolution>192)throw std::runtime_error(uiText("CSG曲面离散精度必须是16–192之间的整数。"));
 auto current=cad->csgDisplayData();if(!force&&cad->scene().isEmpty()&&current["engine"].toString()=="boundary-v3"&&current["geometrySha256"].toString()==hash&&current["resolution"].toInt()==resolution&&QFileInfo::exists(current["payloadFile"].toString()))return;
 QString cache=QDir::current().filePath(".csg-preview-cache/"+hash+"_boundary-v3_"+QString::number(resolution)+".json");QJsonObject display;
 if(!force){QFile file(cache);if(file.open(QIODevice::ReadOnly))display=QJsonDocument::fromJson(file.readAll()).object();if(!display["ok"].toBool()||display["geometrySha256"].toString()!=hash||display["engine"].toString()!="boundary-v3"||!QFileInfo::exists(display["payloadFile"].toString()))display={};}
 if(display.isEmpty()){
  QTemporaryDir temporary;QJsonArray sources;if(!sourceFile.isEmpty())sources.append(sourceFile);auto archive=sourceData.value("archiveImport").toObject();if(!archive["projectRoot"].toString().isEmpty())sources.append(QDir(archive["projectRoot"].toString()).filePath("geometry.xml"));QJsonObject request{{"geometryXml",xml},{"geometryCacheKey",hash},{"resolution",resolution},{"sourceCandidates",sources},{"cacheDirectory",QDir::current().filePath(".csg-engine-cache")}};
  auto input=temporary.filePath("request.json");QFile file(input);if(!file.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法写入CSG显示请求"));file.write(QJsonDocument(request).toJson());file.close();display=geometryImportWorker("surface",input,temporary);QDir().mkpath(QFileInfo(cache).absolutePath());
  QFile mesh(display["payloadFile"].toString());QSaveFile target(cache+".mesh");if(!mesh.open(QIODevice::ReadOnly)||!target.open(QIODevice::WriteOnly))throw std::runtime_error(uiText("无法保存CSG显示网格"));while(!mesh.atEnd()){auto chunk=mesh.read(4*1024*1024);if(chunk.isEmpty()&&mesh.error()!=QFile::NoError)throw std::runtime_error(uiText("CSG显示网格读取失败"));if(target.write(chunk)!=chunk.size())throw std::runtime_error(uiText("CSG显示网格写入失败"));}if(!target.commit())throw std::runtime_error(uiText("CSG显示网格提交失败"));display["payloadFile"]=cache+".mesh";QSaveFile saved(cache);if(saved.open(QIODevice::WriteOnly)){saved.write(QJsonDocument(display).toJson(QJsonDocument::Compact));saved.commit();}
 }
 if(cad->scene().isEmpty())cad->setCsgDisplay(display);
 else cad->call({{"command","load"},{"csgDisplay",display}});
 snapshot=cad->snapshot();refreshGeometryTree();refreshInfo();exportReport->setPlainText(QString(uiText("CSG 显示重建完成\n%1 个栅元 · %2 个已显示实例 · %3 个未解析实例")).arg(display["sampledCells"].toInt()).arg(display["renderedInstances"].toInt()).arg(display["unresolvedCount"].toInt()));appendLog(QString(uiText("逐曲面CSG显示：%1个栅元，%2个实例，%3个三角形；未解决实例%4。")).arg(display["sampledCells"].toInt()).arg(display["renderedInstances"].toInt()).arg(display["triangles"].toInt()).arg(display["unresolvedCount"].toInt()));
}
