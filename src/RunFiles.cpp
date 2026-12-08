#include "RunFiles.h"
#include "Paths.h"
#include <QtXml>
namespace {
QString nativePath(const QString& p,const QString& distro){return p.startsWith("//")?p:fromWslPath(p,distro);}
void writeFile(QString path,QByteArray bytes){
    QSaveFile out(path);
    if(!out.open(QIODevice::WriteOnly)||out.write(bytes)!=bytes.size()||!out.commit())
        throw std::runtime_error(("无法写入 "+path).toStdString());
}
}
QString restoreCadVolumeMaterials(QJsonObject& project){
 const auto report=project.value("cadConversionReport").toObject();
 const QString missing="缺少完整的 DAGMC 体编号与 CAD 实体映射。请保留现有 H5M，或核对实体及材料后再转换。";
 if(report["format"]!="dagmc_h5m"||report["state"]!="exported")return missing;
 auto bodies=project.value("bodies").toArray();
 QHash<QString,int> indices;
 for(int i=0;i<bodies.size();++i){
  const auto body=bodies[i].toObject();
  if(body["brep"].toString().isEmpty()||body["preview"].toBool())return missing;
  if(body["role"]=="profile")continue;
  const auto id=body["id"].toString();
  if(id.isEmpty()||indices.contains(id))return missing;
  indices.insert(id,i);
 }
 if(indices.isEmpty())return missing;
 QSet<int> materials,volumes;
 for(auto value:project.value("materials").toArray())materials.insert(value.toObject()["id"].toInt());
 QHash<QString,int> mapped, effective, original;
 QSet<QString> affected;
 auto overrides=project.value("dagmcMaterialOverrides").toObject();
 for(auto value:report["mapping"].toArray()){
  const auto row=value.toObject();
  const auto id=row["bodyId"].toString();
  const int volume=row["dagmcVolumeId"].toInt(), material=row["materialId"].toInt(-1);
  if(!indices.contains(id)||volume<=0||volumes.contains(volume)||material<0||
     row["sourceCellId"]!=bodies[indices.value(id)].toObject()["cellId"])return missing;
  volumes.insert(volume);++mapped[id];
  if(original.value(id,material)!=material)return missing;
  original[id]=material;
  const auto override=overrides.take(QString::number(volume));
  int assigned=material;
  if(!override.isUndefined()&&!override.isNull()){
   assigned=override.toInt(-1);
   if(!materials.contains(assigned)||assigned<=0)return QString("DAGMC 体 %1 的覆盖材料不存在于工程材料表。").arg(volume);
   affected.insert(id);
  }
  if(effective.value(id,assigned)!=assigned)
   return QString("CAD 实体 %1 中各 DAGMC 体的有效材料不同。请保留 H5M 或先统一该实体的覆盖材料。").arg(id);
  effective[id]=assigned;
 }
 for(auto it=overrides.begin();it!=overrides.end();++it)
  if(!it.value().isNull())return QString("材料覆盖引用的 DAGMC 体 %1 无法对应当前 CAD 实体。").arg(it.key());
 for(auto it=indices.cbegin();it!=indices.cend();++it){
  const auto id=it.key();auto body=bodies[it.value()].toObject();
  if(!mapped.contains(id)||mapped.value(id)!=body["solids"].toInt())return missing;
  if(!affected.contains(id))continue;
  const int current=body["material"].toInt();
  if(current!=original.value(id)&&current!=effective.value(id))
   return QString("CAD 实体 %1 的材料和历史 DAGMC 体覆盖均已修改，请先核对材料指派。").arg(id);
  body["material"]=effective.value(id);bodies[it.value()]=body;
 }
 project["bodies"]=bodies;
 project.remove("dagmcMaterialOverrides");
 return {};
}
void prepareToolPaths(QJsonObject& cfg){
    if(cfg["backend"]!="WSL")return;
    const auto convert=[&cfg](QString group,QStringList keys){
        auto obj=cfg[group].toObject();
        for(const auto& key:keys)if(!obj[key].toString().isEmpty())obj[key]=toWslPath(obj[key].toString());
        cfg[group]=obj;
    };
    convert("solverTasks",{"chainFile","mgLibrary","previousResults"});
    convert("sourceResultTools",{"resultPath","bankPath","referenceStatepoint","candidateStatepoint"});
    convert("dataTools",{"logFile","restartFile","companion"});
    auto data=cfg["dataTools"].toObject();QJsonArray files;
    for(auto f:data["files"].toArray())files.append(toWslPath(f.toString()));
    data["files"]=files;cfg["dataTools"]=data;
}

void exportDrivers(const QDir& folder,bool plasma){
    if(plasma){
    auto deps=folder.filePath("plasma_deps");
    if(!QDir().mkpath(deps))throw std::runtime_error("无法创建等离子体源依赖目录");
    for(const auto& file:QDir(":/scripts/plasma_deps").entryList(QDir::Files)){
        QFile resource(":/scripts/plasma_deps/"+file);QSaveFile target(QDir(deps).filePath(file));
        if(!resource.open(QIODevice::ReadOnly)||!target.open(QIODevice::WriteOnly))throw std::runtime_error("无法复制等离子体源依赖");
        auto bytes=resource.readAll();if(target.write(bytes)!=bytes.size()||!target.commit())throw std::runtime_error("等离子体源依赖写入失败");
    }
    }
    for(QString name:{"model.py","tally_support.py","source_support.py","neutronics.py","runtime_support.py",
                      "neutronics_results.py","neutronics_workflows.py","activation_regions.py","r2s_instance_source.cpp","geometry_tasks.py","solver_tasks.py",
                      "source_result_tools.py","data_tasks.py","activation_groups.py"}){
        QFile resource(":/scripts/"+name);
        QSaveFile target(folder.filePath(name));
        if(!resource.open(QIODevice::ReadOnly)||!target.open(QIODevice::WriteOnly))
            throw std::runtime_error(("无法生成运行文件 "+name).toStdString());
        auto bytes=resource.readAll();
        if(target.write(bytes)!=bytes.size()||!target.commit())throw std::runtime_error(("写入失败 "+name).toStdString());
    }
}

void writeRunFiles(const QString& folder,QJsonObject cfg,std::function<void(QString,int,int)> progress,const QJsonObject& editableCad,const QString& task){
 const QString mode=cfg["geometryMode"].toString();
 if(mode=="csg"){if(cfg["bodies"].toArray().isEmpty())throw std::runtime_error("没有可导出的实体");for(auto b:cfg["bodies"].toArray())if(b.toObject()["role"]!="profile"&&!b.toObject().contains("csg"))throw std::runtime_error("需要先CAD→CSG转换："+b.toObject()["error"].toString().toStdString());}
 if(mode=="xml"&&cfg["geometryXml"].toString().isEmpty())throw std::runtime_error("未导入原始几何XML");
 QDir dir(folder);if(!dir.mkpath("assets"))throw std::runtime_error("无法创建运行资源目录");
 QHash<QString,QString> copied;
 auto stream=[&](QFile& file,QIODevice& destination,QCryptographicHash* hash){
  const QString phase="复制 "+QFileInfo(file).fileName()+"（MiB）";
  constexpr qint64 block=1024*1024;
  const int total=int((file.size()+block-1)/block);
  if(progress)progress(phase,0,total);
  while(!file.atEnd()){
   const auto bytes=file.read(4*block);
   if(bytes.isEmpty()||destination.write(bytes)!=bytes.size())throw std::runtime_error("工程依赖读取或写入失败");
   if(hash)hash->addData(bytes);
   if(progress)progress(phase,file.atEnd()?total:int(file.pos()/block),total);
  }
 };
 auto copyAsset=[&](const QString& name){
  const auto source=nativePath(name,cfg["distro"].toString());
  if(copied.contains(source))return copied.value(source);
  QFile asset(source);
  if(!asset.open(QIODevice::ReadOnly))throw std::runtime_error(("无法读取工程依赖文件："+name).toStdString());
  QTemporaryFile temp(dir.filePath("assets/.omcp-copy-XXXXXX"));
  if(!temp.open())throw std::runtime_error("无法创建依赖文件副本");
  QCryptographicHash hash(QCryptographicHash::Sha256);
  stream(asset,temp,&hash);
  if(!temp.flush())throw std::runtime_error("工程依赖写入失败");
  const auto digest=hash.result().toHex();
  const QString relative="assets/"+QString::fromLatin1(digest.left(20))+"_"+QFileInfo(source).fileName();
  const auto target=dir.filePath(relative);
  if(!QFileInfo::exists(target)){
   if(!temp.rename(target))throw std::runtime_error("无法提交工程依赖文件");
   temp.setAutoRemove(false);
  }
  copied.insert(source,relative);
  return relative;
 };
 auto nuclear=cfg["neutronics"].toObject();
 auto variance=nuclear.value("variance").toObject();
 const bool fullProject=task.isEmpty()||task=="export";
 QString workflow="transport";
 if(task=="run"||task=="restart"||task=="preflight")workflow=nuclear.value("workflow").toString("transport");
 else if(task=="solver-d1s")workflow="d1s";
 else if(task=="solver-mesh-r2s"||task=="solver-instance-r2s")workflow="r2s";
 const auto generators=variance.value("r2sGenerators").toObject();
 const bool neutronOverride=!variance.value("r2sNeutronFile").toString().isEmpty()||!generators.value("neutron").toObject().isEmpty();
 const bool photonOverride=!variance.value("r2sPhotonFile").toString().isEmpty()||!generators.value("photon").toObject().isEmpty()
     ||!variance.value("r2sPhotonSteps").toArray().isEmpty();
 QString profile="ordinary";
 if(workflow=="r2s"){
  if(neutronOverride&&photonOverride)profile="off";
  else if(variance.value("r2sBase")=="model")profile="inherit";
 }else if(workflow=="activation"||workflow=="d1s"){
  profile=variance.value(workflow).toObject().value("mode").toString("ordinary");
 }
 const bool ordinary=profile=="ordinary";
 const bool usesXmlWindows=(ordinary?variance.value("mode").toString("inherit"):profile)=="inherit";
 auto rewriteXml=[&](QString text){
  QDomDocument d;d.setContent(text);
  std::function<void(QDomElement)> walk=[&](QDomElement e){
   for(QString attr:{"filename","file","library"})
    if(e.hasAttribute(attr)&&e.tagName()!="cross_sections"&&e.tagName()!="plot")e.setAttribute(attr,copyAsset(e.attribute(attr)));
   for(auto child=e.firstChildElement();!child.isNull();child=child.nextSiblingElement()){
    const auto tag=child.tagName();
    if(tag=="weight_windows_file"&&!fullProject&&!usesXmlWindows)continue;
    if(e.tagName()!="plot"&&(tag=="filename"||tag=="weight_windows_file")&&!child.text().isEmpty()){
     const auto path=copyAsset(child.text());
     while(!child.firstChild().isNull())child.removeChild(child.firstChild());
     child.appendChild(d.createTextNode(path));
    }else walk(child);
   }
  };
  walk(d.documentElement());return d.toString(2);
 };
 if(mode=="dagmc"){auto source=nativePath(cfg["h5m"].toString(QString()),cfg["distro"].toString());if(!QFileInfo::exists(source))throw std::runtime_error("H5M文件不存在");QFile f(source);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("H5M读取失败");if(QFileInfo(source).canonicalFilePath()!=QFileInfo(dir.filePath("geometry.h5m")).canonicalFilePath()){QSaveFile dst(dir.filePath("geometry.h5m"));if(!dst.open(QIODevice::WriteOnly))throw std::runtime_error("无法写入 H5M");stream(f,dst,nullptr);if(!dst.commit())throw std::runtime_error("H5M 写入失败");}cfg["h5m"]="geometry.h5m";}
 for(QString key:{"geometryXml","settingsXml","plotsXml"})if(cfg.contains(key))cfg[key]=rewriteXml(cfg[key].toString());auto sources=cfg["sources"].toArray();for(int i=0;i<sources.size();++i){auto source=sources[i].toObject();if(source.contains("xml"))source["xml"]=rewriteXml(source["xml"].toString());for(QString key:{"filename","library"})if(source.contains(key))source[key]=copyAsset(source[key].toString());sources[i]=source;}cfg["sources"]=sources;
 if(cfg.contains("cadSnapshotUsed")){
     QDomDocument xml;xml.setContent(cfg["geometryXml"].toString());
     const auto mesh=xml.documentElement().firstChildElement("dagmc_universe").attribute("filename");
     if(progress)progress("核验导出目录内的 H5M 网格",0,0);
     QFile staged(dir.filePath(mesh));QCryptographicHash digest(QCryptographicHash::Sha256);
     const auto expected=cfg["cadSnapshotUsed"].toObject()["meshSha256"].toString().toLatin1();
     if(mesh.isEmpty()||!staged.open(QIODevice::ReadOnly)||!digest.addData(&staged)||digest.result().toHex()!=expected)
         throw std::runtime_error("运行目录内 CAD 输运网格的 SHA-256 与核验记录不符");
 }
 auto tallies=cfg["tallies"].toArray();for(int i=0;i<tallies.size();++i){auto item=tallies[i].toObject();if(item.contains("xml"))item["xml"]=rewriteXml(item["xml"].toString());auto filters=item.value("filters").toArray();for(int j=0;j<filters.size();++j){auto filter=filters[j].toObject();auto mesh=filter["mesh"].toObject();if(mesh.contains("filename")){mesh["filename"]=copyAsset(mesh["filename"].toString());filter["mesh"]=mesh;filters[j]=filter;}}if(item.contains("filters"))item["filters"]=filters;tallies[i]=item;}cfg["tallies"]=tallies;
 if(!nuclear["chainFile"].toString().isEmpty())nuclear["chainFile"]=copyAsset(nuclear["chainFile"].toString());
 auto stageWindow=[&](QJsonObject& settings,const QString& key,bool used){
  const auto name=settings.value(key).toString();
  if(name.isEmpty()||(!fullProject&&!used))return;
  settings[key]=copyAsset(name);
 };
 if(variance.value("mode")=="import")stageWindow(variance,"file",ordinary);
 for(const QString key:{"d1s","activation"}){
  auto profile=variance.value(key).toObject();
  if(profile.value("mode")=="import"){
   stageWindow(profile,"file",workflow==key);
   variance[key]=profile;
  }
 }
 for(const auto key:{"r2sNeutronFile","r2sPhotonFile"})stageWindow(variance,key,workflow=="r2s");
 if(variance.contains("r2sPhotonSteps")){
  auto steps=variance["r2sPhotonSteps"].toArray();
  for(int i=0;i<steps.size();++i){
   auto step=steps[i].toObject();stageWindow(step,"path",workflow=="r2s");steps[i]=step;
  }
  variance["r2sPhotonSteps"]=steps;
 }
 if(!variance.isEmpty())nuclear["variance"]=variance;
 cfg["neutronics"]=nuclear;
 auto solver=cfg["solverTasks"].toObject();
 for(QString k:{"chainFile","previousResults","mgLibrary"}){
  auto name=solver[k].toString();
  if(!name.isEmpty()&&QFileInfo::exists(nativePath(name,cfg["distro"].toString())))solver[k]=copyAsset(name);
 }
 cfg["solverTasks"]=solver;
 auto sourceTools=cfg["sourceResultTools"].toObject();
 if(sourceTools.value("sourceMode")=="bank"){
  auto name=sourceTools["bankPath"].toString();auto relative=copyAsset(name);sourceTools["bankPath"]=relative;
  if(sourceTools["applyBankFactor"].toBool(true)){
   QFile meta(nativePath(name,cfg["distro"].toString())+".json");
   if(!meta.open(QIODevice::ReadOnly))throw std::runtime_error("表面源按母源归一化需要粒子库旁的 .h5.json 文件。");
   writeFile(dir.filePath(relative+".json"),meta.readAll());
  }
 }
 cfg["sourceResultTools"]=sourceTools;
 if(progress)progress("写入运行脚本和工程配置",0,0);
 prepareToolPaths(cfg);exportDrivers(dir,sourceTools.value("sourceMode")=="plasmaMesh");
 auto exported=cfg;exported.remove("document");writeFile(dir.filePath("project.json"),QJsonDocument(exported).toJson());
 if(!editableCad.isEmpty()&&cfg.contains("cadSnapshotUsed")){
  // Keep a relocatable wrapper only for the verified mesh that produced this input.
  const QString wrapper="studio-transport.xml";
  auto bytes=cfg["geometryXml"].toString().toUtf8();
  writeFile(dir.filePath(wrapper),bytes);
  auto report=editableCad["cadConversionReport"].toObject();
  auto binding=report["validatedSnapshot"].toObject();
  binding["geometryFile"]=wrapper;
  binding["geometrySha256"]=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
  report["validatedSnapshot"]=binding;cfg["cadConversionReport"]=report;
 }
 if(!editableCad.isEmpty()){
  cfg["bodies"]=editableCad["bodies"];cfg["cadAssembly"]=editableCad["cadAssembly"];
  cfg["geometryMode"]="csg";cfg.remove("geometryXml");cfg.remove("cadSnapshotUsed");
 }
 cfg["output"]=folder;cfg["exported"]=true;writeFile(dir.filePath("project.omcp"),QJsonDocument(cfg).toJson());
 writeFile(dir.filePath("run.sh"),"#!/usr/bin/env bash\nset -e\ncd -- \"$(dirname -- \"$0\")\"\nexec \"${OPENMC_PYTHON:-python3}\" model.py --run \"$@\"\n");
 writeFile(dir.filePath("run.ps1"),"param([string]$Python='python')\n$ErrorActionPreference='Stop'\nPush-Location $PSScriptRoot\ntry { & $Python model.py --run @args; if($LASTEXITCODE -ne 0){throw 'OpenMC failed'} } finally {Pop-Location}\n");
 writeFile(dir.filePath("README.txt"),QString("OpenMC工程：%1\n需要OpenMC Python API、内核与匹配截面库。\n运行：python model.py --run --threads %2\n或直接在XML生成成功后执行openmc。\n几何与源单位cm/eV。截面库由OPENMC_CROSS_SECTIONS环境变量覆盖。\n库模式：python model.py --run --engine library\ncontrol.json支持run/pause/checkpoint/stop；仅在批次边界响应。\n").arg(cfg["name"].toString(),QString::number(cfg["threads"].toInt())).toUtf8());
}
