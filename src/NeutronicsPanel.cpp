#include "StudioLanguage.h"
#include "NeutronicsPanel.h"
#include "IrradiationSchedule.h"
#include <cmath>
namespace {
QJsonArray numbers(QString text,bool integers=false){QJsonArray out;for(auto s:text.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts)){bool ok;double x=s.toDouble(&ok);if(!ok||!std::isfinite(x)||(integers&&x!=std::floor(x)))throw std::runtime_error(uiText("请填写有效的数值列表"));out.append(x);}return out;}
QString joined(QJsonArray values){QStringList out;for(auto v:values)out<<QString::number(v.toDouble(),'g',14);return out.join(", ");}
double number(QString s,bool zero=false){bool ok;double n=s.toDouble(&ok);if(!ok||!std::isfinite(n)||(zero?n<0:n<=0))throw std::runtime_error(uiText("数值必须有限且为正数（源强允许0）"));return n;}
QString text(QTableWidget* t,int r,int c){return t->item(r,c)?t->item(r,c)->text().trimmed():QString();}
}
QLineEdit* NeutronicsPanel::entry(QFormLayout* form,QString key,QString label,QString initial){auto e=new QLineEdit(initial);e->setObjectName("neutronics_"+key);entries[key]=e;form->addRow(label,e);connect(e,&QLineEdit::textChanged,this,&NeutronicsPanel::changed);return e;}
QComboBox* NeutronicsPanel::choice(QFormLayout* form,QString key,QString label,QList<QPair<QString,QString>> items){auto c=new QComboBox;for(auto i:items)c->addItem(i.first,i.second);choices[key]=c;c->setObjectName("neutronics_"+key);form->addRow(label,c);connect(c,&QComboBox::currentIndexChanged,this,&NeutronicsPanel::changed);return c;}
NeutronicsPanel::NeutronicsPanel(QWidget* parent):QWidget(parent){
 setObjectName("neutronicsPanel");auto layout=new QVBoxLayout(this);tabs=new QTabWidget;layout->addWidget(tabs);
 auto page=[&](QString title){auto body=new QWidget;auto form=new QFormLayout(body);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);auto scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(body);tabs->addTab(scroll,title);return form;};
 auto f=page(uiText("方案"));choice(f,"workflow",uiText("计算流程"),{{uiText("常规中子/光子输运"),"transport"},{uiText("栅元活化与冷却"),"activation"},{uiText("R2S 停机光子输运"),"r2s"}});
 choice(f,"sourceWeights",uiText("源列表权重"),{{uiText("归一化相对权重"),"normalize"},{uiText("保持输入强度"),"keep"}});
 entry(f,"sourceRate",uiText("实际总源强 / s⁻¹"),"0")->setToolTip(uiText("0：只输出每源粒子量。非零：用于结果工程归一化。源列表的强度保留相对比例，运行时归一到总权重1。"));
 entry(f,"relativeErrorLimit",uiText("相对误差提示阈值"),"0.1");entry(f,"mpiRanks",uiText("MPI 进程数"),"1");
 auto note=new QLabel(uiText("CAD长度 mm；计算长度 cm；能量 eV。体积须为计算栅元的有效体积。源强不是模拟粒子数。活化采用初始中子场的独立活化近似，不反馈材料组成变化。"));note->setWordWrap(true);f->addRow(note);
 for(auto pair:QList<QPair<QString,QString>>{{uiText("运行前检查"),"preflight"},{uiText("几何调试运行"),"geometry"},{uiText("运行当前流程"),"run"},{uiText("从检查点续算…"),"restart"},{uiText("读取已有 Statepoint…"),"results"},{uiText("查看运行日志"),"history"}}){auto b=new QPushButton(pair.first);b->setObjectName("neutronicsTask_"+pair.second);f->addRow(b);connect(b,&QPushButton::clicked,this,[this,pair]{emit taskRequested(pair.second);});}
 f=page(uiText("响应"));choice(f,"responseKind",uiText("响应模板"),{{uiText("通量"),"flux"},{uiText("能谱"),"spectrum"},{uiText("核热（耦合光子）"),"heating"},{uiText("局部核热（中子）"),"heating-local"},{uiText("产氚 / TBR贡献"),"tbr"},{uiText("损伤能 / NRT估算"),"damage-energy"},{uiText("有效剂量响应"),"dose"},{uiText("吸收反应率"),"absorption"},{uiText("自定义反应率 / MT"),"reaction"}});
 choice(f,"responseParticle",uiText("粒子"),{{uiText("中子"),"neutron"},{uiText("光子"),"photon"}});choice(f,"domain",uiText("统计范围"),{{uiText("指定栅元"),"cell"},{uiText("规则网格"),"mesh"}});entry(f,"cells",uiText("栅元编号"),"1");entry(f,"score",uiText("自定义score / MT"),"102");entry(f,"energyBounds",uiText("能群边界 eV"),"1e-5,0.5,1e5,1e6,2e7");
 entry(f,"meshDimension",uiText("网格数量 x,y,z"),"20,20,20");entry(f,"meshLower",uiText("网格下界 cm"),"-10,-10,-10");entry(f,"meshUpper",uiText("网格上界 cm"),"10,10,10");choice(f,"doseGeometry",uiText("剂量照射几何"),{{"AP","AP"},{"PA","PA"},{"LLAT","LLAT"},{"RLAT","RLAT"},{"ROT","ROT"},{"ISO","ISO"}});
 auto hint=new QLabel(uiText("剂量采用运行环境 OpenMC 的 ICRP-116 系数，单位 pSv·cm²；它是有效剂量响应，不自动等同于周围剂量当量。多栅元分别计分，不把相关统计量的误差直接相加。"));hint->setWordWrap(true);f->addRow(hint);auto add=new QPushButton(uiText("加入当前工程 Tally 列表"));add->setObjectName("addNeutronicsResponse");f->addRow(add);connect(add,&QPushButton::clicked,this,[this]{try{addResponse();}catch(const std::exception& e){QMessageBox::warning(this,uiText("响应参数"),e.what());}});
 f=page(uiText("体积"));volumes=new QTableWidget(0,5);volumes->setObjectName("neutronicsVolumes");volumes->setHorizontalHeaderLabels({"Cell ID",uiText("有效体积 cm³"),uiText("Ed / eV（可选）"),uiText("原子密度 cm⁻³（可选）"),uiText("体积标准误差 cm³（1σ）")});volumes->horizontalHeader()->moveSection(4,2);volumes->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);volumes->setMinimumHeight(220);f->addRow(volumes);
 auto addVolumeRow=new QPushButton(uiText("添加体积行"));f->addRow(addVolumeRow);connect(addVolumeRow,&QPushButton::clicked,this,[this]{volumes->insertRow(volumes->rowCount());emit changed();});auto selected=new QPushButton(uiText("从选中的CAD实体填入体积"));f->addRow(selected);connect(selected,&QPushButton::clicked,this,&NeutronicsPanel::selectionRequested);auto removeVolume=new QPushButton(uiText("删除选中体积行"));f->addRow(removeVolume);connect(removeVolume,&QPushButton::clicked,this,[this]{volumes->removeRow(volumes->currentRow());emit changed();});auto volumeNote=new QLabel(uiText("不填 Ed 和原子密度时仅报告损伤能。填写后给出 0.8Td/(2Ed) 的 NRT 估算；复合材料的有效 Ed 必须由用户明确给出。CSG 父级裁切后的体积不能用包围盒代替。"));volumeNote->setWordWrap(true);f->addRow(volumeNote);connect(volumes,&QTableWidget::cellChanged,this,[this](int row,int column){
  if(column==0||column==1){QSignalBlocker block(volumes);delete volumes->takeItem(row,4);}
  emit changed();
 });
 buildVariancePages(page(uiText("减方差")));
 f=page(uiText("活化 / R2S"));auto chain=entry(f,"chainFile",uiText("活化链 XML"));auto choose=new QPushButton(uiText("选择活化链…"));f->addRow(choose);connect(choose,&QPushButton::clicked,this,[this,chain]{auto p=QFileDialog::getOpenFileName(this,uiText("活化链"),{},"XML (*.xml)");if(!p.isEmpty())chain->setText(p);});entry(f,"activationCells",uiText("活化 Cell ID"),"1");
 buildActivationGroups(f);
 history=new QTableWidget(0,5);history->setObjectName("irradiationSchedule");history->setHorizontalHeaderLabels({uiText("本步持续时间"),uiText("时间单位\n(s/min/h/d/a)"),uiText("基准源率 (n/s)"),uiText("相对源强\n(无量纲)"),uiText("步末剂量")});history->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);history->setMinimumHeight(210);f->addRow(history);auto step=new QPushButton(uiText("添加辐照 / 冷却步骤"));f->addRow(step);connect(step,&QPushButton::clicked,this,[this]{appendStep({{"unit","d"}},history->rowCount()==0);emit changed();});auto remove=new QPushButton(uiText("删除选中步骤"));f->addRow(remove);connect(remove,&QPushButton::clicked,this,[this]{history->removeRow(history->currentRow());emit changed();});connect(history,&QTableWidget::cellChanged,this,&NeutronicsPanel::changed);
 auto r2sNote=new QLabel(uiText("每步中子源率等于基准源率乘以相对源强（无量纲，默认 1）。冷却步的源率填 0。步长填写本步持续时间，单位可用 s、min、h、d 或 a。勾选需要计算停机光子剂量的步末。可选择材料栅元或装配栅元，缺少有效体积时按实际几何采样。"));r2sNote->setWordWrap(true);f->addRow(r2sNote);
 defaultUi=value()["ui"].toObject();
}
void NeutronicsPanel::prependRunPage(QWidget* page){tabs->insertTab(0,page,uiText("运行参数"));tabs->setCurrentIndex(0);}
void NeutronicsPanel::buildActivationGroups(QFormLayout* form){
 QList<QPair<QString,QString>> modes{{uiText("OpenMC 默认（0 至 100 MeV，1 群）"),"default"}};
 for(const QString name:{"CASMO-2","CASMO-4","CASMO-8","CASMO-16","CASMO-25","ECCO-33","CASMO-40","SCALE-44",
                         "MPACT-51","MPACT-60","MPACT-69","CASMO-70","XMAS-172","VITAMIN-J-175","SCALE-252",
                         "TRIPOLI-315","SHEM-361","LLNL-616","CCFE-709","SCALE-999","UKAEA-1102","ECCO-1968"})
  modes.append(QPair<QString,QString>{name,name});
 modes.append(QPair<QString,QString>{uiText("自定义边界（eV）"),"custom"});
 auto mode=choice(form,"activationGroupMode",uiText("活化中子能群"),modes);
 auto bounds=entry(form,"activationGroupBounds",uiText("群边界 (eV)"),"0, 0.625, 1e5, 1e6, 2e7");
 bounds->setToolTip(uiText("按升序输入边界，包括最低和最高能量。边界之间用逗号或空格分开。"));
 auto update=[=]{form->setRowVisible(bounds,mode->currentData()=="custom");};
 connect(mode,&QComboBox::currentIndexChanged,this,update);update();
 auto note=new QLabel(uiText("栅元活化及栅元、网格、实例 R2S 按这些边界统计中子群通量和微观反应截面。边界应覆盖所需的中子能区。D1S 按母核素统计光子响应并作时间修正，无需设置此能群。"));
 note->setWordWrap(true);form->addRow(note);
}

QJsonValue NeutronicsPanel::activationGroups()const{
 const auto mode=choices["activationGroupMode"]->currentData().toString();
 if(mode=="default")return QJsonValue(QJsonValue::Null);
 if(mode!="custom")return mode;
 const auto raw=entries["activationGroupBounds"]->text();
 const auto error=uiText("活化中子能群至少需要两个有限、非负、严格递增的 eV 边界");
 QJsonArray bounds;
 for(const auto& token:raw.split(QRegularExpression("[,，;；\\s]+"),Qt::SkipEmptyParts)){
  bool ok;const double x=token.toDouble(&ok);
  if(!ok||!std::isfinite(x)||x<0||(!bounds.isEmpty()&&x<=bounds.last().toDouble()))throw std::runtime_error(error);
  bounds.append(x);
 }
 if(bounds.size()<2)throw std::runtime_error(error);
 return bounds;
}

void NeutronicsPanel::setActivationGroups(const QJsonValue& value){
 auto mode=choices["activationGroupMode"];
 const auto imported=mode->findData(true,Qt::UserRole+1);
 if(imported>=0)mode->removeItem(imported);
 if(value.isUndefined()||value.isNull()){mode->setCurrentIndex(0);return;}
 if(value.isString()&&!value.toString().isEmpty()&&value.toString()!="default"&&value.toString()!="custom"){
  const auto name=value.toString();int index=mode->findData(name);
  if(index<0){mode->addItem(name+uiText("（工程指定）"),name);index=mode->count()-1;mode->setItemData(index,true,Qt::UserRole+1);}
  mode->setCurrentIndex(index);return;
 }
 QStringList bounds;
 for(auto edge:value.toArray())bounds<<(edge.isDouble()?QString::number(edge.toDouble(),'g',17):QStringLiteral("?"));
 entries["activationGroupBounds"]->setText(bounds.join(", "));
 mode->setCurrentIndex(mode->findData("custom"));
}

void NeutronicsPanel::buildVariancePages(QFormLayout* page){
 auto categories=new QTabWidget;categories->setObjectName("varianceCategories");page->addRow(categories);
 auto category=[categories](const QString& title){
  auto widget=new QWidget;
  auto form=new QFormLayout(widget);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  categories->addTab(widget,title);return form;
 };
 auto ordinary=category(uiText("普通输运"));
 auto transport=new QGroupBox(uiText("普通中子 / 光子输运"));
 auto f=new QFormLayout(transport);ordinary->addRow(transport);
 choice(f,"varianceMode",uiText("权窗"),{{uiText("沿用原工程设置"),"inherit"},{uiText("关闭"),"off"},{uiText("加载 weight_windows.h5"),"import"},{uiText("MAGIC 自动生成"),"magic"}});
 auto ww=entry(f,"weightWindows",uiText("权窗文件"));auto browse=new QPushButton(uiText("选择权窗文件…"));f->addRow(browse);
 connect(browse,&QPushButton::clicked,this,[this,ww]{
  auto p=QFileDialog::getOpenFileName(this,uiText("选择普通输运权窗"),ww->text(),uiText("OpenMC 权窗 (*.h5 *.hdf5)"));
  if(!p.isEmpty())ww->setText(p);
 });
 entry(f,"wwDimension",uiText("权窗网格数量"),"10,10,10");entry(f,"wwLower",uiText("权窗下界 cm"),"-10,-10,-10");entry(f,"wwUpper",uiText("权窗上界 cm"),"10,10,10");entry(f,"wwEnergy",uiText("权窗能群 eV"),"1e-5,2e7");
 choice(f,"wwApply",uiText("生成时应用权窗"),{{uiText("逐批应用并更新"),"true"},{uiText("仅生成权窗文件"),"false"}});
 choice(f,"wwParticle",uiText("权窗粒子"),{{uiText("中子"),"neutron"},{uiText("光子"),"photon"}});
 choice(f,"entropy",uiText("本征值熵网格"),{{uiText("关闭"),"false"},{uiText("使用上方网格范围"),"true"}});
 auto activation=new QGroupBox(uiText("独立栅元活化 · 辐照中子输运"));ordinary->addRow(activation);
 buildWorkflowWindow(new QFormLayout(activation),"activation");
 buildWorkflowWindow(category("D1S"),"d1s");
 auto r2s=category("R2S");
 choice(r2s,"r2sBase",uiText("未单独设置的阶段"),{{uiText("沿用原工程中的同粒子权窗"),"model"},{uiText("复用普通输运中的同粒子权窗"),"ordinary"}});
 buildStageWindows(r2s);
}

void NeutronicsPanel::buildWorkflowWindow(QFormLayout* f,const QString& key){
 const bool d1s=key=="d1s";
 auto note=new QLabel(d1s?uiText("D1S 在一次耦合中子–光子输运中统计活化光子。可加载中子、光子或包含两者的 HDF5 权窗。")
                          :uiText("权窗作用于计算反应率的辐照中子输运。混合权窗文件只取中子条目，库存积分使用该中子场。"));
 note->setWordWrap(true);f->addRow(note);
 QList<QPair<QString,QString>> modes{{uiText("沿用原工程设置"),"inherit"},{uiText("复用普通输运设置"),"ordinary"},
                                    {uiText("关闭"),"off"},{uiText("加载权窗文件"),"import"},{uiText("MAGIC 自动生成"),"magic"}};
 auto mode=choice(f,key+"Mode",uiText("权窗"),modes);
 if(!d1s)mode->setCurrentIndex(mode->findData("ordinary"));
 const int fileRow=f->rowCount();
 auto file=entry(f,key+"File",uiText("权窗文件"));auto browse=new QPushButton(uiText("选择权窗文件…"));f->addRow(browse);
 connect(browse,&QPushButton::clicked,this,[this,file]{
  auto p=QFileDialog::getOpenFileName(this,uiText("选择权窗"),file->text(),uiText("OpenMC 权窗 (*.h5 *.hdf5)"));
  if(!p.isEmpty())file->setText(p);
 });
 const int generatorRow=f->rowCount();
 if(d1s)choice(f,key+"Particle",uiText("生成权窗的粒子"),{{uiText("中子"),"neutron"},{uiText("光子"),"photon"}});
 entry(f,key+"Dimension",uiText("网格数 x,y,z"),"10,10,10");
 entry(f,key+"Lower",uiText("网格下界 cm"),"-10,-10,-10");entry(f,key+"Upper",uiText("网格上界 cm"),"10,10,10");
 entry(f,key+"Energy",uiText("能群边界 eV"),"1e-5,2e7");
 choice(f,key+"Apply",uiText("生成时应用权窗"),{{uiText("仅生成文件"),"false"},{uiText("逐批应用并更新"),"true"}});
 const int end=f->rowCount();
 auto visible=[=]{
  for(int i=fileRow;i<generatorRow;++i)f->setRowVisible(i,mode->currentData()=="import");
  for(int i=generatorRow;i<end;++i)f->setRowVisible(i,mode->currentData()=="magic");
 };
 connect(mode,&QComboBox::currentIndexChanged,this,visible);visible();
 auto run=new QPushButton(d1s?uiText("运行 D1S"):uiText("运行栅元活化"));run->setObjectName("runWindow_"+key);f->addRow(run);
 connect(run,&QPushButton::clicked,this,[this,d1s]{
  if(d1s)emit taskRequested("solver-d1s");
  else{auto c=choices["workflow"];c->setCurrentIndex(c->findData("activation"));emit taskRequested("run");}
 });
}
void NeutronicsPanel::buildStageWindows(QFormLayout* page){
 for(const QString stage:{"Neutron","Photon"}){
  const bool photon=stage=="Photon";
  const QString key="r2s"+stage;
  auto box=new QGroupBox(photon?uiText("R2S 衰变光子阶段"):uiText("R2S 辐照中子阶段"));
  auto f=new QFormLayout(box);page->addRow(box);
  QList<QPair<QString,QString>> modes{{uiText("加载指定文件，留空沿用上方设置"),"file"},{uiText("生成 MAGIC 权窗"),"magic"}};
  if(photon)modes.append(QPair<QString,QString>{uiText("按步末时间加载已生成权窗"),"steps"});
  auto mode=choice(f,key+"Mode",uiText("阶段权窗"),modes);
  auto row=new QHBoxLayout;auto file=new QLineEdit;
  file->setObjectName("neutronics_"+key+"File");entries[key+"File"]=file;file->setClearButtonEnabled(true);
  auto select=new QPushButton(uiText("浏览…"));row->addWidget(file);row->addWidget(select);f->addRow(uiText("权窗文件"),row);
  connect(file,&QLineEdit::textChanged,this,&NeutronicsPanel::changed);
  connect(select,&QPushButton::clicked,this,[this,file]{
   const auto path=QFileDialog::getOpenFileName(this,uiText("选择阶段权窗"),file->text(),uiText("OpenMC 权窗 (*.h5 *.hdf5)"));
   if(!path.isEmpty())file->setText(path);
  });
  const int generationRow=f->rowCount();
  entry(f,key+"Dimension",uiText("网格数 x,y,z"),"10,10,10");
  entry(f,key+"Lower",uiText("网格下界 cm"),"-10,-10,-10");entry(f,key+"Upper",uiText("网格上界 cm"),"10,10,10");
  entry(f,key+"Energy",uiText("能群边界 eV"),photon?"1e3,2e7":"1e-5,2e7");
  choice(f,key+"Apply",uiText("生成时应用权窗"),{{uiText("仅生成文件"),"false"},{uiText("逐批应用并更新"),"true"}});
  const int afterGeneration=f->rowCount();
  if(photon){
   photonWindowSteps=new QTableWidget(0,3);photonWindowSteps->setObjectName("r2sPhotonWindowSteps");
   photonWindowSteps->setHorizontalHeaderLabels({uiText("步末"),uiText("累计时间 (s)"),uiText("光子权窗文件")});
   photonWindowSteps->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
   photonWindowSteps->horizontalHeader()->setStretchLastSection(true);
   photonWindowSteps->setEditTriggers(QAbstractItemView::NoEditTriggers);photonWindowSteps->setMaximumHeight(140);
   f->addRow(photonWindowSteps);
  }
  const auto visible=[=]{
   const auto action=mode->currentData().toString();
   f->setRowVisible(1,action=="file");
   for(int i=generationRow;i<afterGeneration;++i)f->setRowVisible(i,action=="magic");
   if(photon)f->setRowVisible(afterGeneration,action=="steps");
  };
  connect(mode,&QComboBox::currentIndexChanged,this,visible);visible();
 }
 auto hint=new QLabel(uiText("中子权窗使用工程辐照源。光子权窗使用各勾选步末的活化衰变源，每个有源步末输出独立 HDF5。"));
 hint->setWordWrap(true);page->addRow(hint);
 auto workflow=choice(page,"r2sWindowWorkflow",uiText("生成使用的 R2S 流程"),{{uiText("栅元 R2S"),"cell"},{uiText("网格 R2S"),"mesh"},{uiText("实例 R2S"),"instance"}});
 auto generate=new QPushButton(uiText("运行 R2S 并生成所选阶段的权窗"));generate->setObjectName("runR2sWindowGeneration");
 page->addRow(generate);connect(generate,&QPushButton::clicked,this,[this,workflow]{
  if(choices["r2sNeutronMode"]->currentData()!="magic"&&choices["r2sPhotonMode"]->currentData()!="magic"){
   QMessageBox::information(this,uiText("生成权窗"),uiText("请在需要生成的阶段选择“生成 MAGIC 权窗”。"));return;
  }
  auto stage=workflow->currentData().toString();
  if(stage=="cell"){choices["workflow"]->setCurrentIndex(choices["workflow"]->findData("r2s"));emit taskRequested("run");}
  else emit taskRequested("solver-"+stage+"-r2s");
 });
 auto buttons=new QHBoxLayout;useGeneratedWindows=new QPushButton(uiText("应用本次生成的权窗"));
 useGeneratedWindows->setObjectName("applyGeneratedR2sWindows");useGeneratedWindows->setEnabled(false);
 auto open=new QPushButton(uiText("从生成清单加载…"));buttons->addWidget(useGeneratedWindows);buttons->addWidget(open);page->addRow(buttons);
 auto apply=[this](const QString& path){
  if(path.isEmpty())return;
  try{applyStageWindowReport(path);}catch(const std::exception& e){QMessageBox::warning(this,uiText("加载阶段权窗"),QString::fromUtf8(e.what()));}
 };
 connect(useGeneratedWindows,&QPushButton::clicked,this,[this,apply]{apply(generatedWindowReport);});
 connect(open,&QPushButton::clicked,this,[this,apply]{apply(QFileDialog::getOpenFileName(this,uiText("打开 R2S 权窗清单"),{},uiText("权窗清单 (r2s-weight-window-report.json);;JSON (*.json)")));});
}

void NeutronicsPanel::setGeneratedWindowReport(const QString& path){
 generatedWindowReport=path;useGeneratedWindows->setEnabled(!path.isEmpty());useGeneratedWindows->setToolTip(path);
}

void NeutronicsPanel::setPhotonWindowSteps(const QJsonArray& rows){
 photonWindowSteps->setRowCount(0);
 for(auto v:rows){
  auto step=v.toObject();int row=photonWindowSteps->rowCount();photonWindowSteps->insertRow(row);
  const QStringList fields{QString::number(step["timeIndex"].toInt()),QString::number(step["timeSeconds"].toDouble(),'g',17),step["path"].toString()};
  for(int i=0;i<fields.size();++i){auto item=new QTableWidgetItem(fields[i]);item->setToolTip(fields[i]);photonWindowSteps->setItem(row,i,item);}
 }
}

QJsonArray NeutronicsPanel::photonSteps()const{
 QJsonArray rows;
 for(int i=0;i<photonWindowSteps->rowCount();++i)
  rows.append(QJsonObject{{"timeIndex",text(photonWindowSteps,i,0).toInt()},{"timeSeconds",text(photonWindowSteps,i,1).toDouble()},{"path",text(photonWindowSteps,i,2)}});
 return rows;
}

void NeutronicsPanel::applyStageWindowReport(const QString& path){
 QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error(uiText("无法打开权窗清单"));
 auto report=QJsonDocument::fromJson(file.readAll()).object();
 if(report.value("schema").toInt()!=1||!report.value("stages").isArray())throw std::runtime_error(uiText("R2S 权窗清单格式无效"));
 const auto base=QFileInfo(path).absoluteDir();
 QString neutron;QJsonArray photons;QSet<int> times;
 for(auto v:report["stages"].toArray()){
  auto stage=v.toObject();if(stage["state"]=="zero_decay_photon_source")continue;
  const auto filename=base.absoluteFilePath(stage["path"].toString());
  if(stage["state"]!="generated"||stage["path"].toString().isEmpty()||!QFileInfo(filename).isFile())
   throw std::runtime_error((uiText("无法读取生成的阶段权窗：")+filename).toStdString());
  if(stage["particle"]=="neutron"&&neutron.isEmpty()){neutron=filename;continue;}
  const int time=stage["timeIndex"].toInt();
  if(stage["particle"]!="photon"||time<1||times.contains(time)||!stage["timeSeconds"].isDouble()||stage["timeSeconds"].toDouble()<=0)
   throw std::runtime_error(uiText("权窗清单含有无效或重复的阶段"));
  times.insert(time);photons.append(QJsonObject{{"timeIndex",time},{"timeSeconds",stage["timeSeconds"]},{"path",filename}});
 }
 if(neutron.isEmpty()&&photons.isEmpty())throw std::runtime_error(uiText("清单中没有可应用的权窗文件"));
 if(!neutron.isEmpty()){entries["r2sNeutronFile"]->setText(neutron);choices["r2sNeutronMode"]->setCurrentIndex(0);}
 if(!photons.isEmpty()){setPhotonWindowSteps(photons);choices["r2sPhotonMode"]->setCurrentIndex(choices["r2sPhotonMode"]->findData("steps"));}
 emit changed();
}
QJsonObject NeutronicsPanel::value()const{
 QJsonObject out{{"schema",1},{"workflow",choices["workflow"]->currentData().toString()},{"sourceRate",number(entries["sourceRate"]->text(),true)},{"relativeErrorLimit",number(entries["relativeErrorLimit"]->text())},{"normalizeSourceWeights",choices["sourceWeights"]->currentData()=="normalize"}};
 double ranks=number(entries["mpiRanks"]->text());if(ranks!=std::floor(ranks))throw std::runtime_error(uiText("MPI进程数必须为整数"));out["mpiRanks"]=ranks;
 QJsonObject ui;for(auto it=entries.begin();it!=entries.end();++it)ui[it.key()]=it.value()->text();for(auto it=choices.begin();it!=choices.end();++it)ui[it.key()]=it.value()->currentData().toString();out["ui"]=ui;
 auto mesh=[&](QString prefix){auto dim=numbers(entries[prefix+"Dimension"]->text(),true),lo=numbers(entries[prefix+"Lower"]->text()),hi=numbers(entries[prefix+"Upper"]->text());if(dim.size()!=3||lo.size()!=3||hi.size()!=3)throw std::runtime_error(uiText("网格需要三个坐标"));for(int i=0;i<3;++i)if(dim[i].toDouble()<1||hi[i].toDouble()<=lo[i].toDouble())throw std::runtime_error(uiText("网格数量或边界无效"));return QJsonObject{{"type","regular"},{"dimension",dim},{"lower_left",lo},{"upper_right",hi}};};
 QJsonObject variance{{"mode",choices["varianceMode"]->currentData().toString()},{"file",entries["weightWindows"]->text()}};if(variance["mode"]=="magic"){variance["onTheFly"]=choices["wwApply"]->currentData()=="true";variance["mesh"]=mesh("ww");variance["energyBounds"]=numbers(entries["wwEnergy"]->text());variance["particle"]=choices["wwParticle"]->currentData().toString();}
 auto generation=[&](const QString& key){
  const auto energy=numbers(entries[key+"Energy"]->text());
  if(energy.size()<2)throw std::runtime_error(uiText("权窗至少需要两个能群边界"));
  for(int i=0;i<energy.size();++i)if(energy[i].toDouble()<0||(i&&energy[i].toDouble()<=energy[i-1].toDouble()))
   throw std::runtime_error(uiText("权窗能群边界须非负且严格递增"));
  return QJsonObject{{"onTheFly",choices[key+"Apply"]->currentData()=="true"},{"mesh",mesh(key)},{"energyBounds",energy}};
 };
 for(const QString key:{"activation","d1s"}){
  auto mode=choices[key+"Mode"]->currentData().toString();
  QJsonObject plan;
  if(mode=="magic"){
   plan=generation(key);
   plan["particle"]=key=="activation"?QString("neutron"):choices[key+"Particle"]->currentData().toString();
  }
  if(mode=="import")plan["file"]=entries[key+"File"]->text().trimmed();
  plan["mode"]=mode;variance[key]=plan;
 }
 variance["r2sBase"]=choices["r2sBase"]->currentData().toString();
 QJsonObject generators;
 for(const QString stage:{"Neutron","Photon"}){
  const QString key="r2s"+stage;auto mode=choices[key+"Mode"]->currentData().toString();
  if(mode=="magic"){
   generators[stage.toLower()]=generation(key);
  }else if(mode=="steps"){
   const auto steps=photonSteps();
   if(steps.isEmpty())throw std::runtime_error(uiText("请先从生成清单加载逐步光子权窗"));
   variance["r2sPhotonSteps"]=steps;
  }else{
   const auto path=entries[key+"File"]->text().trimmed();if(!path.isEmpty())variance[key+"File"]=path;
  }
 }
 if(!generators.isEmpty())variance["r2sGenerators"]=generators;
 out["variance"]=variance;if(choices["entropy"]->currentData()=="true")out["entropyMesh"]=mesh("ww");
 QJsonObject vv,dpa,volumeErrors;for(int r=0;r<volumes->rowCount();++r){if(text(volumes,r,0).isEmpty())continue;auto id=numbers(text(volumes,r,0),true);if(id.size()!=1||id[0].toInt()<=0)throw std::runtime_error(uiText("Cell ID需要正整数"));auto key=QString::number(id[0].toInt());if(vv.contains(key))throw std::runtime_error(uiText("体积表有重复Cell ID"));vv[key]=number(text(volumes,r,1));
 if(!text(volumes,r,4).isEmpty())volumeErrors[key]=number(text(volumes,r,4),true);
 if(!text(volumes,r,2).isEmpty()||!text(volumes,r,3).isEmpty())dpa[key]=QJsonObject{{"displacementEnergyEV",number(text(volumes,r,2))},{"atomDensityCm3",number(text(volumes,r,3))}};}out["cellVolumes"]=vv;out["cellVolumeStdCm3"]=volumeErrors;out["dpa"]=dpa;
 out["chainFile"]=entries["chainFile"]->text();out["activationCells"]=numbers(entries["activationCells"]->text(),true);
 auto groups=activationGroups();if(!groups.isNull())out["activationEnergyGroups"]=groups;
 QJsonArray steps,indices;
 for(int r=0;r<history->rowCount();++r){
  const bool dose=history->item(r,4)->checkState()==Qt::Checked;
  steps.append(QJsonObject{{"duration",number(text(history,r,0))},{"unit",text(history,r,1)},
      {"sourceRate",number(text(history,r,2),true)},{"relativeStrength",number(text(history,r,3),true)},{"doseAtEnd",dose}});
  if(dose)indices.append(r+1);
 }
 out["schedule"]=steps;out["photonTimeIndices"]=indices;return out;
}
void NeutronicsPanel::setValue(const QJsonObject& value){
 QSignalBlocker b(this);auto ui=defaultUi;auto suppliedUi=value["ui"].toObject();for(auto it=suppliedUi.begin();it!=suppliedUi.end();++it)ui[it.key()]=it.value();for(auto it=ui.begin();it!=ui.end();++it){if(entries.contains(it.key()))entries[it.key()]->setText(it.value().toString());if(choices.contains(it.key())){auto c=choices[it.key()];c->setCurrentIndex(qMax(0,c->findData(it.value().toString())));}}
 if(value.contains("normalizeSourceWeights"))choices["sourceWeights"]->setCurrentIndex(value["normalizeSourceWeights"].toBool()?0:1);
 if(!value.isEmpty()){for(QString k:{"sourceRate","relativeErrorLimit","mpiRanks"})if(value.contains(k)&&!suppliedUi.contains(k))entries[k]->setText(QString::number(value[k].toDouble(),'g',14));auto c=choices["workflow"];c->setCurrentIndex(qMax(0,c->findData(value["workflow"].toString("transport"))));entries["chainFile"]->setText(value["chainFile"].toString());if(value.contains("activationCells"))entries["activationCells"]->setText(joined(value["activationCells"].toArray()));auto variance=value["variance"].toObject();choices["varianceMode"]->setCurrentIndex(qMax(0,choices["varianceMode"]->findData(variance.value("mode").toString("inherit"))));entries["weightWindows"]->setText(variance["file"].toString());for(auto key:{"r2sNeutronFile","r2sPhotonFile"})entries[key]->setText(variance.value(key).toString());choices["wwApply"]->setCurrentIndex(variance["onTheFly"].toBool(true)?0:1);auto mesh=variance["mesh"].toObject();if(value.contains("entropyMesh")){choices["entropy"]->setCurrentIndex(1);if(mesh.isEmpty())mesh=value["entropyMesh"].toObject();}if(!mesh.isEmpty()){entries["wwDimension"]->setText(joined(mesh["dimension"].toArray()));entries["wwLower"]->setText(joined(mesh["lower_left"].toArray()));entries["wwUpper"]->setText(joined(mesh["upper_right"].toArray()));}if(variance.contains("energyBounds"))entries["wwEnergy"]->setText(joined(variance["energyBounds"].toArray()));if(variance.contains("particle"))choices["wwParticle"]->setCurrentIndex(qMax(0,choices["wwParticle"]->findData(variance["particle"].toString())));}
 setActivationGroups(value.value("activationEnergyGroups"));
 const auto var=value["variance"].toObject();const auto plans=var["r2sGenerators"].toObject();
 auto select=[&](const QString& key,const QString& val){
  auto combo=choices[key];combo->setCurrentIndex(qMax(0,combo->findData(val)));
 };
 select("r2sBase",var["r2sBase"].toString(var.isEmpty()?"model":"ordinary"));
 for(const QString key:{"activation","d1s"}){
  const auto plan=var[key].toObject();
  select(key+"Mode",plan["mode"].toString(key=="d1s"&&var.isEmpty()?"inherit":"ordinary"));
  if(plan.contains("file"))entries[key+"File"]->setText(plan["file"].toString());
  if(plan.contains("mesh")){
   auto mesh=plan["mesh"].toObject();
   entries[key+"Dimension"]->setText(joined(mesh["dimension"].toArray()));
   entries[key+"Lower"]->setText(joined(mesh["lower_left"].toArray()));
   entries[key+"Upper"]->setText(joined(mesh["upper_right"].toArray()));
  }
  if(plan.contains("energyBounds"))entries[key+"Energy"]->setText(joined(plan["energyBounds"].toArray()));
  if(plan.contains("onTheFly"))select(key+"Apply",plan["onTheFly"].toBool()?"true":"false");
  if(key=="d1s"&&plan.contains("particle"))select(key+"Particle",plan["particle"].toString());
 }
 setGeneratedWindowReport({});setPhotonWindowSteps(var["r2sPhotonSteps"].toArray());
 for(const QString stage:{"Neutron","Photon"}){
  const QString key="r2s"+stage;auto plan=plans[stage.toLower()].toObject();auto model=choices[key+"Mode"];
  model->setCurrentIndex(model->findData(!plan.isEmpty()?"magic":stage=="Photon"&&photonWindowSteps->rowCount()?"steps":"file"));
  if(plan.isEmpty())continue;
  const auto mesh=plan["mesh"].toObject();
  entries[key+"Dimension"]->setText(joined(mesh["dimension"].toArray()));entries[key+"Lower"]->setText(joined(mesh["lower_left"].toArray()));
  entries[key+"Upper"]->setText(joined(mesh["upper_right"].toArray()));entries[key+"Energy"]->setText(joined(plan["energyBounds"].toArray()));
  choices[key+"Apply"]->setCurrentIndex(choices[key+"Apply"]->findData(plan["onTheFly"].toBool(true)?"true":"false"));
 }
 volumes->setRowCount(0);auto vv=value["cellVolumes"].toObject();for(auto it=vv.begin();it!=vv.end();++it){const auto sigma=value["cellVolumeStdCm3"].toObject().value(it.key());
 addVolume(it.key().toInt(),it.value().toDouble(),sigma.isDouble()?std::optional<double>(sigma.toDouble()):std::nullopt);auto d=value["dpa"].toObject()[it.key()].toObject();if(!d.isEmpty()){int r=volumes->rowCount()-1;volumes->setItem(r,2,new QTableWidgetItem(QString::number(d["displacementEnergyEV"].toDouble())));volumes->setItem(r,3,new QTableWidgetItem(QString::number(d["atomDensityCm3"].toDouble(),'g',14)));}}
 history->setRowCount(0);
 const auto steps=value["schedule"].toArray();
 const auto selected=IrradiationSchedule::doseSteps(steps,value["photonTimeIndices"].toArray());
 for(int i=0;i<steps.size();++i)appendStep(steps[i].toObject(),selected.contains(i+1));
}
void NeutronicsPanel::appendStep(const QJsonObject& row,bool selected){
 QSignalBlocker block(history);
 const int r=history->rowCount();
 history->insertRow(r);
 const QStringList fields{QString::number(row["duration"].toDouble(1.),'g',17),row["unit"].toString("s"),
     QString::number(row["sourceRate"].toDouble(),'g',17),QString::number(row["relativeStrength"].toDouble(1.),'g',17)};
 for(int c=0;c<fields.size();++c)history->setItem(r,c,new QTableWidgetItem(fields[c]));
 history->setItem(r,4,IrradiationSchedule::doseItem(selected));
}
void NeutronicsPanel::addVolume(int id,double volume,std::optional<double> standardError){
 {
  QSignalBlocker block(volumes);
  int row=0;
  while(row<volumes->rowCount()&&text(volumes,row,0).toInt()!=id)++row;
  if(row==volumes->rowCount())volumes->insertRow(row);
  volumes->setItem(row,0,new QTableWidgetItem(QString::number(id)));
  volumes->setItem(row,1,new QTableWidgetItem(QString::number(volume,'g',16)));
  if(standardError)volumes->setItem(row,4,new QTableWidgetItem(QString::number(*standardError,'g',16)));
  else delete volumes->takeItem(row,4);
 }
 emit changed();
}
void NeutronicsPanel::addResponse(){
 auto kind=choices["responseKind"]->currentData().toString(),particle=choices["responseParticle"]->currentData().toString();QJsonArray filters;auto cells=numbers(entries["cells"]->text(),true);
 if(choices["domain"]->currentData()=="cell"){if(cells.isEmpty())throw std::runtime_error(uiText("请指定统计栅元"));filters.append(QJsonObject{{"type","cell"},{"bins",cells}});}else {auto dimension=numbers(entries["meshDimension"]->text(),true),lo=numbers(entries["meshLower"]->text()),hi=numbers(entries["meshUpper"]->text());if(dimension.size()!=3||lo.size()!=3||hi.size()!=3)throw std::runtime_error(uiText("网格需要三个数值"));filters.append(QJsonObject{{"type","mesh"},{"mesh",QJsonObject{{"type","regular"},{"dimension",dimension},{"lower_left",lo},{"upper_right",hi}}}});}
 if(kind!="heating")filters.append(QJsonObject{{"type","particle"},{"bins",QJsonArray{particle}}});
 QString score=kind=="spectrum"||kind=="dose"?"flux":kind=="tbr"?"H3-production":kind=="reaction"?entries["score"]->text().trimmed():kind;
 if(kind=="spectrum"){auto energy=numbers(entries["energyBounds"]->text());if(energy.size()<2)throw std::runtime_error(uiText("能谱至少需要两个边界"));filters.append(QJsonObject{{"type","energy"},{"bins",energy}});}
 if((kind=="tbr"||kind=="damage-energy"||kind=="heating-local")&&particle!="neutron")throw std::runtime_error(uiText("该响应模板需要中子"));
 emit responseRequested(QJsonObject{{"name",choices["responseKind"]->currentText()+" / "+particle},{"scores",QJsonArray{score}},{"filters",filters},{"response",QJsonObject{{"kind",kind},{"particle",particle},{"standard","icrp116"},{"geometry",choices["doseGeometry"]->currentData().toString()}}}});
}
