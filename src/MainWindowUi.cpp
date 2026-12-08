#include "StudioLanguage.h"
#include "ModelEditors.h"
#include "RuntimePicker.h"
#include "MainWindow.h"
#include "Paths.h"
#include "StudioAppearance.h"
#include <QDesktopServices>
namespace {
QIcon commandIcon(const QString& name,QStyle* style){
 if(name=="check")return style->standardIcon(QStyle::SP_DialogApplyButton);
 if(name=="new")return style->standardIcon(QStyle::SP_FileIcon);
 if(name=="open")return style->standardIcon(QStyle::SP_DialogOpenButton);
 if(name=="save")return style->standardIcon(QStyle::SP_DialogSaveButton);
 if(name=="saveAs"){
   auto pix=style->standardIcon(QStyle::SP_DialogSaveButton).pixmap(24,24);
   QPainter painter(&pix);painter.setRenderHint(QPainter::Antialiasing);
   painter.setPen(QPen(Qt::white,6,Qt::SolidLine,Qt::RoundCap));painter.drawLine(14,20,21,13);
   painter.setPen(QPen(QColor("#356997"),3.5,Qt::SolidLine,Qt::RoundCap));painter.drawLine(14,20,21,13);
   painter.end();
   return QIcon::fromTheme(QIcon::ThemeIcon::DocumentSaveAs,QIcon(pix));
 }
 if(name=="run")return style->standardIcon(QStyle::SP_MediaPlay);
 if(name=="pause")return style->standardIcon(QStyle::SP_MediaPause);
 if(name=="stop"){QPixmap image(24,24);image.fill(Qt::transparent);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(QColor("#c94949"));p.drawRoundedRect(5,5,14,14,2,2);return QIcon(image);}
 if(name=="import")return style->standardIcon(QStyle::SP_ArrowDown);
 if(name=="export")return style->standardIcon(QStyle::SP_ArrowUp);
 QPixmap pix(24,24);pix.fill(Qt::transparent);QPainter p(&pix);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(QColor("#52667d"),3,Qt::SolidLine,Qt::RoundCap));
 if(name=="results"){
   p.setPen(QPen(QColor("#52667d"),1.7));p.drawRoundedRect(QRectF(2,3,20,17),2,2);
   p.setPen(QPen(QColor("#257ca5"),2.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
   p.drawPolyline(QPolygonF({{5,15},{9,10},{12,13},{18,7}}));
 } else if(name=="build"){p.drawLine(5,20,17,6);p.setPen(QPen(QColor("#db9a35"),6,Qt::SolidLine,Qt::RoundCap));p.drawLine(11,5,20,12);}
 else {p.drawEllipse(4,4,16,16);p.drawLine(12,7,12,17);p.drawLine(7,12,17,12);}
 return QIcon(pix);
}
}
void MainWindow::buildMenus(){
 auto file=menuBar()->addMenu(uiText("文件"));auto edit=menuBar()->addMenu(uiText("编辑"));auto view=menuBar()->addMenu(uiText("视图"));auto geometry=menuBar()->addMenu(uiText("几何"));auto project=menuBar()->addMenu(uiText("工程"));auto debug=menuBar()->addMenu(uiText("调试"));auto help=menuBar()->addMenu(uiText("帮助"));auto about=menuBar()->addMenu(uiText("关于软件"));
 auto add=[&](QMenu* menu,QString key,QString label,QString icon,std::function<void()> fn,QKeySequence shortcut={}){auto a=new QAction(commandIcon(icon,style()),label,this);a->setObjectName("action_"+key);a->setShortcut(shortcut);a->setToolTip(label);connect(a,&QAction::triggered,this,[this,fn,key]{protect([this,fn,key]{if((key.startsWith("simplecad_")&&key!="simplecad_measure")||key.startsWith("create")||QStringList{"Fuse","Cut","Common","fillet","chamfer","translate"}.contains(key))ensureEditableGeometry();fn();});});menu->addAction(a);actions[key]=a;return a;};
 StudioLanguage::addMenu(*this);
 add(help,"userGuide",uiText("使用说明书"),"help",[]{StudioLanguage::openGuide();});
 auto toolsMenu=project->addMenu(uiText("计算工具"));
 for(int i=0;i<toolGroup->count();++i){
  auto action=toolsMenu->addAction(toolGroup->itemText(i));
  connect(action,&QAction::triggered,this,[this,i]{tabs->setCurrentWidget(toolsPage);toolGroup->setCurrentIndex(i);});
 }
 add(file,"new",uiText("新建工程"),"new",[this]{if(maybeSave())newProject();},QKeySequence::New);
 add(file,"open",uiText("打开 .omcp…"),"open",[this]{auto p=QFileDialog::getOpenFileName(this,uiText("打开工程"),{},"OpenMC Studio (*.omcp)");if(!p.isEmpty())open(p);},QKeySequence::Open);
 add(file,"importGeometry",uiText("导入…"),"import",[this]{chooseGeometryImport(GeometryFilter::OpenMC);});
 add(file,"importArchive",uiText("导入完整OpenMC ZIP…"),"import",[this]{importArchive();});
 add(file,"importProject",uiText("导入已有 OpenMC 工程…"),"import",[this]{importExisting();});
 add(file,"save",uiText("保存工程"),"save",[this]{save();},QKeySequence::Save);add(file,"saveAs",uiText("另存为…"),"saveAs",[this]{save(true);},QKeySequence::SaveAs)->setIconText(uiText("另存为"));file->addSeparator();add(file,"exit",uiText("退出"),"stop",[this]{close();},QKeySequence::Quit);
 add(edit,"undo",uiText("CAD 撤销"),"edit",[this]{cad->call({{"command","undo"}});cadDirty=true;sync();},QKeySequence::Undo);add(edit,"redo",uiText("CAD 重做"),"edit",[this]{cad->call({{"command","redo"}});cadDirty=true;sync();},QKeySequence::Redo);
 add(edit,"editXml",uiText("编辑原始 CSG XML…"),"edit",[this]{editGeometryXml();});
 auto worldFrame=add(view,"worldFrame",uiText("显示世界框"),"view",[this]{cad->setVisible({"world"},actions["worldFrame"]->isChecked());});worldFrame->setCheckable(true);worldFrame->setChecked(cad->isWorldVisible());
 add(view,"fit",uiText("适合全部几何"),"view",[this]{cad->call({{"command","fit"}});},QKeySequence("V,F"));
 for(int i=0;i<infoTabs->count();++i){int index=i;add(view,"view"+QString::number(i),infoTabs->tabText(i),"view",[this,index]{infoTabs->setCurrentIndex(index);});}
 add(geometry,"cad",uiText("适合原生工作区"),"geometry",[this]{startCad();});add(geometry,"importStep",uiText("导入几何"),"import",[this]{chooseGeometryImport();});add(geometry,"importXml",uiText("导入OpenMC几何…"),"import",[this]{chooseGeometryImport(GeometryFilter::OpenMC);});add(geometry,"reverse",uiText("CSG曲面重建 / 显示"),"geometry",[this]{reconstruct();});add(geometry,"sync",uiText("同步 CAD 文档"),"geometry",[this]{sync();});add(geometry,"convert","CAD → CSG（GEOUNED）","geometry",[this]{sync(true);});add(geometry,"exportCadGeometry",uiText("导出CAD几何（GEOUNED / cad_to_dagmc）…"),"export",[this]{exportCadGeometry();});geometry->addSeparator();
 for(QString shape:{"Box","Sphere","Cylinder","Cone"})add(geometry,"create"+shape,uiText("创建 ")+shape,"geometry",[this,shape]{primitive(shape);});
 for(auto pair:QList<QPair<QString,QString>>{{uiText("并集"),"Fuse"},{uiText("差集"),"Cut"},{uiText("交集"),"Common"}})add(geometry,pair.second,pair.first,"geometry",[this,pair]{cad->call({{"command","boolean"},{"operation",pair.second}});cadDirty=true;sync();});
 for(QString kind:{"fillet","chamfer"})add(geometry,kind,kind=="fillet"?uiText("边倒圆角…"):uiText("边倒角…"),"geometry",[this,kind]{cad->beginDirectEdit(kind);});add(geometry,"translate",uiText("平移选中体…"),"geometry",[this]{bool ok;auto text=QInputDialog::getText(this,uiText("平移"),"dx,dy,dz / mm",QLineEdit::Normal,"0,0,0",&ok);if(!ok)return;auto parts=text.split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts);if(parts.size()!=3)throw std::runtime_error(uiText("需要三个数值"));QJsonArray values;for(auto p:parts){bool valid;auto value=p.toDouble(&valid);if(!valid)throw std::runtime_error(uiText("平移数值无效"));values.append(value);}cad->call({{"command","translate"},{"position",values}});cadDirty=true;sync();});
 auto simple=geometry->addMenu(uiText("SimpleCAD 直接建模"));for(auto pair:QList<QPair<QString,QString>>{{"rectangle",uiText("矩形")},{"circle",uiText("圆")},{"polygon",uiText("多边形")},{"extrude",uiText("拉伸")},{"push_pull",uiText("推拉面")},{"rotate",uiText("旋转")},{"scale",uiText("缩放")},{"grid",uiText("矩形阵列")},{"radial",uiText("圆周阵列")},{"slice",uiText("平面剖分")},{"loft",uiText("放样")},{"sweep",uiText("扫掠")},{"copy",uiText("复制")},{"delete",uiText("删除")},{"measure",uiText("测量")}}){auto action=add(simple,"simplecad_"+pair.first,pair.second,"geometry",[this,pair]{simpleCadCommand(pair.first);});action->setIcon(StudioAppearance::icon(pair.first));QString icon=pair.first=="push_pull"||pair.first=="extrude"?"pushpull":pair.first=="grid"||pair.first=="radial"?"pattern":pair.first;QIcon upstream(":/third_party/SimpleCAD/Resources/icons/"+icon+".svg");if(!upstream.isNull())action->setIcon(upstream);}
 add(project,"preflight",uiText("运行前检查"),"check",[this]{runTask("preflight");});add(project,"restart",uiText("从检查点续算…"),"run",[this]{runTask("restart");});add(project,"results",uiText("打开计算结果…"),"results",[this]{readResults();});add(project,"resultsWindow",uiText("在独立窗口查看结果"),"open",[this]{
     QProcess viewer;
     auto env=QProcessEnvironment::systemEnvironment();
     env.insert("OPENMC_VIEWER_BACKEND",choices["backend"]->currentText());
     env.insert("OPENMC_VIEWER_DISTRO",line("distro"));env.insert("OPENMC_VIEWER_PYTHON",line("python"));
     viewer.setProcessEnvironment(env);
     QString program=QCoreApplication::applicationDirPath()+"/OpenMCResultsViewer";
#ifdef Q_OS_WIN
     program+=".exe";
#endif
     viewer.setProgram(program);
     if(!lastResultFile.isEmpty())viewer.setArguments({lastResultFile});
     if(!viewer.startDetached())error(uiText("无法启动结果查看器：")+viewer.errorString());
 });add(project,"history",uiText("运行日志"),"open",[this]{showRunLog();});add(file,"recover",uiText("打开自动恢复快照…"),"open",[this]{auto path=QFileDialog::getOpenFileName(this,uiText("自动恢复"),QDir::current().filePath("recovery"),uiText("工程 (*.omcp)"));if(!path.isEmpty())open(path);});
 add(project,"export",uiText("导出完整 OpenMC 工程…"),"export",[this]{generate();});add(project,"xml",uiText("生成 XML / 校验配置"),"export",[this]{run(false);});project->addSeparator();add(project,"build",uiText("编译 OpenMC 内核"),"build",[this]{jobKind="build";compile();},QKeySequence("Ctrl+B"));add(project,"stopBuild",uiText("停止编译"),"stop",[this]{stop();});add(project,"run",uiText("运行仿真"),"run",[this]{run(true);},QKeySequence("Ctrl+R"));add(project,"stop",uiText("停止仿真"),"stop",[this]{stop();},QKeySequence("Shift+F5"));
 add(debug,"geometryDebug",uiText("几何重叠检查运行"),"debug",[this]{runTask("geometry");});
 add(debug,"pause",uiText("暂停（批次边界）"),"pause",[this]{engineControl("pause");});add(debug,"resume",uiText("继续仿真"),"run",[this]{engineControl("run");});add(debug,"step",uiText("单步一批"),"run",[this]{engineControl("step");});add(debug,"checkpoint",uiText("保存 Statepoint 检查点"),"save",[this]{engineControl("checkpoint");});
 add(help,"docs",uiText("OpenMC 官方文档"),"help",[]{QDesktopServices::openUrl(QUrl("https://docs.openmc.org/en/stable/"));});add(help,"tallyDocs",uiText("Tally 支持范围"),"help",[this]{QFile f(":/data/tally-capabilities.json");f.open(QIODevice::ReadOnly);auto data=QJsonDocument::fromJson(f.readAll()).object();QDialog dialog(this);dialog.setWindowTitle(uiText("Tally 支持范围"));dialog.resize(670,520);
 auto layout=new QVBoxLayout(&dialog);auto browser=new QPlainTextEdit;browser->setReadOnly(true);QStringList lines{data["target"].toString(),"",uiText("计分项")};
 auto scores=data["scores"].toObject();for(auto i=scores.begin();i!=scores.end();++i)lines<<i.key()+"　"+i.value().toString();
 lines<<""<<uiText("筛选器");for(auto f:data["filters"].toArray())lines<<f.toString();lines<<""<<uiText("扩展");for(auto e:data["extensions"].toArray())lines<<e.toString();
 browser->setPlainText(lines.join('\n'));layout->addWidget(browser);dialog.exec();});
 add(geometry,"makeEditable",uiText("将当前XML / H5M转为可编辑CAD"),"geometry",[this]{ensureEditableGeometry(true);});
 add(geometry,"checkConversion",uiText("运行检查"),"check",[this]{infoTabs->setCurrentWidget(conversionPanel);});
 add(geometry,"interference",uiText("几何干涉检查"),"geometry",[this]{checkInterference();});
 auto cadTools=new QToolBar(uiText("CAD建模"),cad);cadTools->setObjectName("cadViewportToolbar");cadTools->setMovable(false);cadTools->setIconSize(QSize(22,22));cadTools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);for(auto pair:QList<QPair<QString,QString>>{{uiText("适应窗口"),"fit"},{uiText("等轴测"),"iso"},{"XY","xy"},{"YZ","yz"},{"XZ","xz"},{uiText("主视图·选中体"),"front"}}){auto action=cadTools->addAction(pair.first);auto widget=cadTools->widgetForAction(action);if(widget)widget->setObjectName("view_"+pair.second);connect(action,&QAction::triggered,this,[this,pair]{cad->call(pair.second=="fit"?QJsonObject{{"command","fit"}}:QJsonObject{{"command","view"},{"orientation",pair.second},{"selectedOnly",pair.second=="front"}});});if(pair.second=="xz"){for(auto annotation:QList<QPair<QString,QString>>{{uiText("网格标尺"),"grid"},{uiText("坐标原点"),"origin"}}){auto toggle=cadTools->addAction(annotation.first);toggle->setCheckable(true);toggle->setObjectName("action_"+annotation.second);connect(toggle,&QAction::toggled,this,[this,annotation](bool enabled){cad->call({{"command","annotations"},{annotation.second,enabled}});});}}}showSources=cadTools->addAction(uiText("显示粒子源"));showSources->setObjectName("showSourceOverlay");showSources->setCheckable(true);showSources->setChecked(true);view->addAction(showSources);
 connect(showSources,&QAction::toggled,this,[this]{refreshSources();});
 cadTools->addSeparator();for(QString key:{"checkConversion","interference","createBox","createCylinder","simplecad_rectangle","simplecad_circle","simplecad_extrude","simplecad_push_pull","translate","simplecad_rotate","simplecad_scale","simplecad_grid","fillet","chamfer","simplecad_measure"})cadTools->addAction(actions[key]);qobject_cast<QVBoxLayout*>(cad->layout())->insertWidget(1,cadTools);
 auto operationLayout=new QVBoxLayout(geometryOperations);auto operationTabs=new QTabWidget;operationTabs->setObjectName("geometryOperationTabs");operationLayout->addWidget(operationTabs);
 auto operationPage=[&](QString title,QStringList keys){auto panel=new QWidget;auto grid=new QGridLayout(panel);grid->setAlignment(Qt::AlignTop);int n=0;for(auto key:keys){auto button=new QToolButton;button->setDefaultAction(actions[key]);button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);button->setIconSize(QSize(22,22));button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);button->setFixedHeight(32);grid->addWidget(button,n/3,n%3);++n;}operationTabs->addTab(panel,title);};
 operationPage(uiText("基本几何"),{"createBox","createSphere","createCylinder","createCone"});
 operationPage(uiText("编辑体"),{"translate","simplecad_rotate","simplecad_scale","simplecad_copy","simplecad_delete","Fuse","Cut","Common","fillet","chamfer","simplecad_measure"});
 operationPage("SimpleCAD",{"simplecad_rectangle","simplecad_circle","simplecad_polygon","simplecad_extrude","simplecad_push_pull","simplecad_grid","simplecad_radial","simplecad_slice","simplecad_loft","simplecad_sweep"});
 auto a=add(about,"about",uiText("软件信息…"),"help",[this]{showAbout(0);});add(about,"acknowledgements",uiText("致谢…"),"help",[this]{showAbout(1);});add(about,"contact",uiText("联系作者…"),"help",[this]{showAbout(2);});
 auto toolbar=addToolBar(uiText("常用命令"));toolbar->setObjectName("mainToolbar");toolbar->setIconSize(QSize(12,12));toolbar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);toolbar->setMovable(true);auto toolbarFont=toolbar->font();toolbarFont.setPointSizeF(toolbarFont.pointSizeF()*.8);toolbar->setFont(toolbarFont);toolbar->setStyleSheet("QToolBar#mainToolbar{spacing:3px;padding:2px}QToolBar#mainToolbar QToolButton{padding:2px 3px}");
 for(QString key:{"new","open","save","saveAs","importStep","export","build","stopBuild","run","pause","resume","stop","results"}){if(key=="build"||key=="run"||key=="results")toolbar->addSeparator();toolbar->addAction(actions[key]);if(key=="results")actions[key]->setIconText(uiText("打开计算结果"));if(key=="importStep"){actions[key]->setToolTip(uiText("导入几何：STEP / XML / H5M / Python"));}}
 view->addAction(toolbar->toggleViewAction());auto descriptionAction=descriptionDock->toggleViewAction();descriptionAction->setText(uiText("工程说明 / 导出文件"));descriptionAction->setObjectName("action_descriptionPanel");view->addAction(descriptionAction);actions["descriptionPanel"]=descriptionAction;
}
void MainWindow::buildUi(){
 auto split=new QSplitter;split->setObjectName("workspaceSplitter");tabs=new QTabWidget;tabs->setObjectName("configurationTabs");tabs->setMinimumWidth(390);tabs->setMaximumWidth(600);split->addWidget(tabs);
 auto right=new QSplitter(Qt::Vertical);auto upper=new QSplitter;cad=new CadSession;upper->addWidget(cad);
 description=new QPlainTextEdit;description->setObjectName("projectDescription");description->setReadOnly(true);description->setMinimumWidth(230);auto box=new QGroupBox(uiText("工程内容 / 导出文件"));auto layout=new QVBoxLayout(box);filePreview=new QComboBox;filePreview->addItems({uiText("当前工程说明"),"geometry.xml","materials.xml","settings.xml","tallies.xml","model.py",uiText("工程包清单"),uiText("工程包解析报告"),"r2s_config.json","normalization_config.json","deployment_report.json","data/nuclear_data_requirements.json"});filePreview->setItemData(0,"projectSummary");filePreview->setItemData(6,"archiveManifest");filePreview->setItemData(7,"archiveReport");filePreview->setObjectName("filePreview");layout->addWidget(filePreview);layout->addWidget(description);connect(filePreview,&QComboBox::currentIndexChanged,this,[this]{if(filePreview->currentIndex()==0)refreshInfo();else refreshPreview();});descriptionDock=new QDockWidget(uiText("工程说明 / 导出文件"),this);descriptionDock->setObjectName("projectDescriptionDock");descriptionDock->setFeatures(QDockWidget::DockWidgetClosable);descriptionDock->setWidget(box);upper->addWidget(descriptionDock);upper->setSizes({800,300});right->addWidget(upper);
 infoTabs=new QTabWidget;infoTabs->setObjectName("inspectionTabs");
 auto textTab=[&](QString label,QString name){auto t=new QPlainTextEdit;t->setReadOnly(true);t->setObjectName(name);infoTabs->addTab(t,label);return t;};
 geometryInfo=new QPlainTextEdit(this);geometryInfo->hide();auto geometryPage=new QSplitter;geometryPage->setObjectName("geometryInformationSplit");geometryProperties=new QPlainTextEdit;geometryProperties->setObjectName("geometryProperties");geometryProperties->setReadOnly(true);geometryExpression=new QPlainTextEdit;geometryExpression->setObjectName("geometryExpression");geometryExpression->setReadOnly(true);geometryPage->addWidget(geometryProperties);geometryPage->addWidget(geometryExpression);geometryPage->setSizes({450,450});infoTabs->addTab(geometryPage,uiText("几何信息"));materialInfo=new DefinitionInfo(DefinitionInfo::Kind::Material);infoTabs->addTab(materialInfo,uiText("材料信息"));tallyInfo=new DefinitionInfo(DefinitionInfo::Kind::Tally);infoTabs->addTab(tallyInfo,uiText("Tally 信息"));exportReport=textTab(uiText("导出报告"),"exportReport");buildConversionPanel();right->addWidget(infoTabs);right->setSizes({650,240});split->addWidget(right);split->setSizes({430,1100});setCentralWidget(split);
 sourceInfo=new DefinitionInfo(DefinitionInfo::Kind::Source);infoTabs->addTab(sourceInfo,uiText("粒子源信息"));
 auto page=[&](const QString& title){
  auto contents=new QWidget;auto form=new QFormLayout(contents);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  auto scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(contents);
  tabs->addTab(scroll,title);return form;
 };
 auto projectForm=page(uiText("工程"));
 auto section=[projectForm](const QString& title){
  auto box=new QGroupBox(title);auto form=new QFormLayout(box);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  projectForm->addRow(box);return form;
 };
 auto f=section(uiText("工程配置"));field(f,"name",uiText("工程名称"),"Untitled");projectFile=new QLineEdit;projectFile->setReadOnly(true);projectFile->setPlaceholderText(uiText("尚未保存 .omcp"));f->addRow(uiText("工程文件"),projectFile);field(f,"description",uiText("工程说明"),"");auto output=field(f,"output",uiText("导出 / 运行目录"),"");auto choose=new QPushButton(uiText("选择输出目录…"));f->addRow(choose);connect(choose,&QPushButton::clicked,this,[this,output]{auto p=QFileDialog::getExistingDirectory(this,uiText("选择输出目录"),output->text());if(!p.isEmpty()){output->setText(p);exportPath=p;}});
 f=page(uiText("几何"));
 bodies=new QTableWidget(0,4,this);bodies->setObjectName("geometryTable");bodies->setHorizontalHeaderLabels({uiText("栅元 ID"),uiText("实体"),uiText("材料 ID"),uiText("状态")});bodies->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);bodies->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);bodies->setMinimumHeight(220);bodies->hide();geometryGrouping=new QComboBox;geometryGrouping->setObjectName("geometryGrouping");geometryGrouping->addItems({uiText("原始层级 · 零件区分着色"),uiText("按材料分组 · 材料着色")});f->addRow(geometryGrouping);geometryTree=new QTreeWidget;geometryTree->setObjectName("geometryHierarchy");geometryTree->setHeaderLabels({uiText("世界 / 装配 / 几何体"),uiText("编号"),uiText("材料")});geometryTree->setIconSize(QSize(14,14));geometryTree->setIndentation(16);geometryTree->setAllColumnsShowFocus(true);geometryTree->setUniformRowHeights(true);geometryTree->setStyleSheet("QTreeView::item{height:22px}QTreeView::item:selected{background:#d5e7f7;color:#18374e}");geometryTree->setSelectionMode(QAbstractItemView::ExtendedSelection);geometryTree->setContextMenuPolicy(Qt::CustomContextMenu);geometryTree->header()->setStretchLastSection(false);geometryTree->header()->setSectionResizeMode(0,QHeaderView::Stretch);geometryTree->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);geometryTree->header()->setSectionResizeMode(2,QHeaderView::ResizeToContents);geometryTree->setMinimumHeight(250);f->addRow(geometryTree);auto importGeometryButton=new QPushButton(uiText("导入几何…"));importGeometryButton->setObjectName("importGeometryButton");importGeometryButton->setToolTip("STEP / OpenMC XML / H5M / Python");f->addRow(importGeometryButton);
 auto structure=new QPushButton(uiText("CSG 阵列、周期边界与材料…"));f->addRow(structure);connect(structure,&QPushButton::clicked,this,[this]{protect([this]{
 if(choices["geometryMode"]->currentText()=="dagmc"){auto changes=sourceData["dagmcMaterialOverrides"].toObject();if(editDagmcMaterials(this,changes,sourceData["cadConversionReport"].toObject()["mapping"].toArray(),materialPanel->items())){sourceData["dagmcMaterialOverrides"]=changes;mark();}return;}
 if(choices["geometryMode"]->currentText()!="xml")throw std::runtime_error(uiText("该编辑器用于 OpenMC XML 几何。请先导入原生几何或导出的 OpenMC 工程。"));
 auto xml=sourceData["geometryXml"].toString();if(editGeometryStructure(this,xml,materialPanel->items())){sourceData["geometryXml"]=xml;cadDirty=false;mark();reconstruct();}});});connect(importGeometryButton,&QPushButton::clicked,this,[this]{protect([this]{chooseGeometryImport();});});geometryOperations=new QGroupBox(uiText("几何操作"));geometryOperations->setObjectName("geometryOperations");f->addRow(geometryOperations);connect(geometryGrouping,&QComboBox::currentIndexChanged,this,[this]{refreshGeometryTree();});connect(geometryTree,&QTreeWidget::itemSelectionChanged,this,&MainWindow::geometrySelectionChanged);connect(geometryTree,&QTreeWidget::customContextMenuRequested,this,[this](QPoint p){auto item=geometryTree->itemAt(p);if(item&&!item->isSelected()){geometryTree->clearSelection();item->setSelected(true);}QStringList ids;
 QStringList nodes;if(item)geometryTreeTargets(ids,nodes);
 geometryContextMenu(geometryTree->viewport()->mapToGlobal(p),ids,nodes,true);});
 auto treeDelete=new QShortcut(QKeySequence::Delete,geometryTree);treeDelete->setContext(Qt::WidgetShortcut);
 connect(treeDelete,&QShortcut::activated,this,[this]{protect([this]{
  QStringList ids,nodes;geometryTreeTargets(ids,nodes);deleteGeometryObjects(ids,nodes);
 });});
 connect(geometryTree,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem* item,int column){if(updatingGeometryTree||column!=0)return;if(item->data(0,Qt::UserRole).toString()=="world"){bool visible=item->checkState(0)!=Qt::Unchecked;QTimer::singleShot(0,this,[this,visible]{cad->setVisible({"world"},visible);});return;}QStringList ids;std::function<void(QTreeWidgetItem*)> collect=[&](QTreeWidgetItem* i){auto id=i->data(0,Qt::UserRole).toString();if(!id.isEmpty()&&id!="world")ids<<id;for(int k=0;k<i->childCount();++k)collect(i->child(k));};collect(item);bool visible=item->checkState(0)!=Qt::Unchecked;QTimer::singleShot(0,this,[this,ids,visible]{cad->setVisible(ids,visible);});});connect(bodies,&QTableWidget::cellChanged,this,[this]{mark();refreshInfo();});connect(bodies,&QTableWidget::itemSelectionChanged,this,&MainWindow::refreshInfo);
 choice(f,"cadExportFormat",uiText("CAD导出方式"),{"openmc_xml","openmc_py","dagmc_h5m"});connect(choices["cadExportFormat"],&QComboBox::currentTextChanged,this,[this]{if(conversionResults->topLevelItemCount())conversionSummary->setText(uiText("转换路线已改变，请重新检查。结果属于上次选择的路线。"));});auto convertGeometry=new QPushButton(uiText("按所选方式导出CAD几何…"));f->addRow(convertGeometry);connect(convertGeometry,&QPushButton::clicked,this,[this]{protect([this]{exportCadGeometry();});});field(f,"dagmcMinSize",uiText("H5M最小网格 cm"),"0.1");field(f,"dagmcMaxSize",uiText("H5M最大网格 cm"),"1");field(f,"world",uiText("输运世界半径 cm"),"100");field(f,"worldCenter",uiText("输运世界中心 cm"),"0,0,0");choice(f,"worldAuto",uiText("仅越界时扩展世界"),{"true","false"});choice(f,"geometryMode",uiText("工程几何来源"),{"csg","xml","dagmc"})->setToolTip(uiText("csg：原生CAD文档，导出目标由CAD导出方式选择；xml：保留原始XML；dagmc：已有H5M文件。"));field(f,"maxPreviewCells",uiText("CAD反转换实例上限"),"1000");field(f,"csgSurfaceResolution",uiText("CSG曲面离散精度（16–192）"),"64");auto refreshCsg=new QPushButton(uiText("刷新CSG曲面重建显示"));refreshCsg->setObjectName("refreshCsgDisplay");f->addRow(refreshCsg);connect(refreshCsg,&QPushButton::clicked,this,[this]{protect([this]{buildCsgDisplay(true);mark();});});
 auto sourceModeChanged=[this,convertGeometry](const QString& mode){
  const bool editable=mode=="csg";
  choices["cadExportFormat"]->setEnabled(editable);
  choices["cadExportFormat"]->setToolTip(editable?uiText("运行、运行前检查和导出均使用所选 CAD 转换方式。"):uiText("当前直接使用已有输运几何。导入为可编辑 CAD 后可选择转换方式。"));
  convertGeometry->setEnabled(editable);
  if(editable&&!loading&&!sourceData.value("dagmcMaterialOverrides").toObject().isEmpty())
   protect([this]{sync();});
 };
 connect(choices["geometryMode"],&QComboBox::currentTextChanged,this,sourceModeChanged);
 sourceModeChanged(choices["geometryMode"]->currentText());
 auto reverse=new QPushButton(uiText("导入XML（保留原定义 / 只读预览）…"));f->addRow(reverse);connect(reverse,&QPushButton::clicked,this,[this]{protect([this]{importGeometry();});});
 auto importPython=new QPushButton(uiText("导入 OpenMC Python…"));importPython->setObjectName("importOpenmcPythonButton");f->addRow(importPython);
 connect(importPython,&QPushButton::clicked,this,[this]{protect([this]{chooseGeometryImport(GeometryFilter::Python);});});
 field(f,"h5m","DAGMC H5M","");auto h5button=new QPushButton(uiText("导入 H5M 并显示 / 编辑…"));f->addRow(h5button);connect(h5button,&QPushButton::clicked,this,[this]{protect([this]{chooseGeometryImport(GeometryFilter::H5m);});});
 auto info=new QLabel(uiText("CAD采用mm，源、tally和OpenMC采用cm。\nXML重建用于显示和CAD查看；原始XML作为输运定义保留。修改重建实体后需明确切换到CAD→CSG，不能悄悄替换原模型。"));info->setWordWrap(true);f->addRow(info);

 materialPanel=new LibraryPanel("materials",":/data/materials.json");tabs->addTab(materialPanel,uiText("材料"));tallyPanel=new LibraryPanel("tallies",":/data/tallies.json");tabs->addTab(tallyPanel,"Tally");materials=new QPlainTextEdit(this);materials->hide();
 connect(materialPanel,&LibraryPanel::changed,this,[this]{materials->setPlainText(QJsonDocument(materialPanel->items()).toJson());mark();refreshGeometryTree();refreshInfo();});connect(tallyPanel,&LibraryPanel::changed,this,[this]{mark();refreshInfo();});
 connect(materialPanel,&LibraryPanel::selected,this,[this](QJsonObject o){inspectingGeometryMaterial=false;materialInfo->display(o);if(!loading&&tabs->currentWidget()==materialPanel)infoTabs->setCurrentWidget(materialInfo);});connect(tallyPanel,&LibraryPanel::selected,this,[this](QJsonObject o){tallyInfo->display(o);if(!loading&&tabs->currentWidget()==tallyPanel)infoTabs->setCurrentWidget(tallyInfo);});
 sourcePanel=new LibraryPanel("sources",":/data/sources.json");tabs->insertTab(3,sourcePanel,uiText("粒子源"));connect(sourcePanel,&LibraryPanel::changed,this,[this]{choices["sourceDefinition"]->setCurrentText("sources");choices["preserveImportedSource"]->setCurrentText("false");mark();refreshInfo();});
 connect(sourcePanel,&LibraryPanel::selected,this,[this](QJsonObject source){
  sourceInfo->display(source);
  if(!loading&&tabs->currentWidget()==sourcePanel)infoTabs->setCurrentWidget(sourceInfo);
 });
 auto sourceModeRow=new QWidget;auto sourceModeLayout=new QFormLayout(sourceModeRow);choice(sourceModeLayout,"sourceDefinition",uiText("实际源定义"),{"sources","settingsXml"})->setToolTip(uiText("sources使用当前工程粒子源列表；settingsXml保留导入工程的原始源定义。"));qobject_cast<QVBoxLayout*>(sourcePanel->layout())->insertWidget(0,sourceModeRow);
 sourcePreviewInfo=new QLabel;sourcePreviewInfo->setWordWrap(true);sourcePreviewInfo->setObjectName("sourcePreviewInfo");sourceModeLayout->addRow(sourcePreviewInfo);
 connect(choices["sourceDefinition"],&QComboBox::currentTextChanged,this,[this]{if(!loading)refreshSources();});
 f=page(uiText("输运"));auto runPage=tabs->widget(tabs->count()-1);choice(f,"mode",uiText("运行模式"),{"fixed source","eigenvalue"});field(f,"particles",uiText("每批粒子数"),"10000");field(f,"batches",uiText("批次数"),"10");field(f,"inactive",uiText("非活跃批次"),"0");field(f,"seed",uiText("随机数种子"),"1");field(f,"threads",uiText("线程数"),"4");choice(f,"photonTransport",uiText("耦合光子输运"),{"false","true"});
 choice(f,"engine",uiText("运行引擎"),{"subprocess","library"});auto settingsField=field(f,"settingsOverrides",uiText("高级 Settings JSON"),"{}");
 auto physicsButton=new QPushButton(uiText("温度、共振与输运方式…"));f->addRow(physicsButton);
 connect(physicsButton,&QPushButton::clicked,this,[this,settingsField]{auto doc=QJsonDocument::fromJson(settingsField->text().toUtf8());if(!doc.isObject()){error(uiText("高级 Settings 需要是 JSON 对象"));return;}auto cfg=doc.object();if(editTransportOptions(this,cfg))settingsField->setText(QString::fromUtf8(QJsonDocument(cfg).toJson(QJsonDocument::Compact)));});
 auto advanced=new QCheckBox(uiText("显示高级 Settings JSON"));f->addRow(advanced);f->setRowVisible(settingsField,false);connect(advanced,&QCheckBox::toggled,this,[f,settingsField](bool shown){f->setRowVisible(settingsField,shown);});auto note=new QLabel(uiText("subprocess：标准OpenMC可执行程序。\nlibrary：独立工作进程加载libopenmc，支持批次进度、暂停、继续和检查点。\n高级JSON可设置ifp_n_generation、trigger_max_batches、temperature等原生Settings属性。\n两种方式均由软件管理；无需将Linux内核加载到Windows进程。"));note->setWordWrap(true);f->addRow(note);progress=new QProgressBar;progress->setRange(0,100);f->addRow(uiText("当前进度"),progress);
 // Legacy mesh fields are retained for v0.1 .omcp migration, not presented as
 // a second active tally editor. New tallies live exclusively in tallyPanel.
 auto legacy=new QWidget(this);legacy->hide();auto lf=new QFormLayout(legacy);choice(lf,"particle","",{"neutron","photon"});field(lf,"source","","0,0,0");field(lf,"energy","","14000000");choice(lf,"angular","",{"isotropic","directional"});field(lf,"direction","","0,0,1");choice(lf,"preserveImportedSource","",{"false","true"});field(lf,"mesh","","20,20,20");field(lf,"lower","","-20,-20,-20");field(lf,"upper","","20,20,20");field(lf,"scores","","flux");field(lf,"energyBins","","");
 f=section(uiText("环境配置"));
#ifdef Q_OS_WIN
 auto runtimePicker=new QPushButton(uiText("查找已安装的 WSL 内核…"));f->addRow(runtimePicker);
 connect(runtimePicker,&QPushButton::clicked,this,[this]{auto env=chooseInstalledRuntime(this);if(env.size()!=3)return;choices["backend"]->setCurrentText("WSL");fields["distro"]->setText(env[0]);fields["python"]->setText(env[1]);fields["openmc"]->setText(env[2]);mark();});
 choice(f,"backend",uiText("执行环境"),{"WSL","Native"});field(f,"distro",uiText("WSL 发行版"),"Ubuntu-24.04");
 const QString pythonDefault="python3",openmcDefault="openmc";
#else
 choice(f,"backend",uiText("执行环境"),{"Native"});
 auto distro=field(f,"distro",uiText("WSL 发行版"),"");f->setRowVisible(distro,false);
 const QString pythonPath=QStandardPaths::findExecutable("python3"),openmcPath=QStandardPaths::findExecutable("openmc");
 const QString pythonDefault=pythonPath.isEmpty()?"python3":pythonPath,openmcDefault=openmcPath.isEmpty()?"openmc":openmcPath;
#endif
 field(f,"dagmcPython","cad_to_dagmc Python",qEnvironmentVariable("STUDIO_DAGMC_PYTHON"));
 field(f,"freecad","GEOUNED / SimpleCAD Python",qEnvironmentVariable("STUDIO_FREECAD_PYTHON"));
 field(f,"python","OpenMC Python",pythonDefault);field(f,"openmc",uiText("OpenMC 可执行文件"),openmcDefault);
 auto xs=field(f,"crossSections","cross_sections.xml","");auto select=new QPushButton(uiText("选择截面库索引…"));f->addRow(select);connect(select,&QPushButton::clicked,this,[this,xs]{auto p=QFileDialog::getOpenFileName(this,uiText("选择索引"),{},"XML (*.xml)");if(!p.isEmpty())xs->setText(choices["backend"]->currentText()=="WSL"?toWslPath(p):p);});field(f,"openmcSource",uiText("OpenMC 源码目录"),"");field(f,"openmcBuild",uiText("OpenMC 构建目录"),"");auto tip=new QLabel(uiText("WSL中Python、OpenMC、截面和编译目录使用Linux路径。XML库索引内部路径也必须能在运行环境读取。内核编译需要CMake、编译器和HDF5开发依赖。"));tip->setWordWrap(true);f->addRow(tip);
 for(auto key:{"freecad","dagmcPython","dagmcMinSize","dagmcMaxSize"})connect(fields[key],&QLineEdit::textChanged,this,[this]{if(conversionResults->topLevelItemCount())conversionSummary->setText(uiText("转换环境或网格参数已改变，请重新检查。"));});
 buildNeutronicsUi(runPage);buildToolsUi();buildRunLog();buildMenus();
 const QList<QWidget*> panels={tabs,infoTabs,descriptionDock,menuBar(),statusBar(),
     findChild<QToolBar*>("mainToolbar"),cad->findChild<QToolBar*>("cadViewportToolbar")};
 const QList<QSplitter*> splitters={split,right,upper};
 connect(cad,&CadSession::fullScreenRequested,this,
  [this,panels,splitters,visible=QList<QWidget*>{},sizes=QList<QByteArray>{},previous=Qt::WindowStates{}](bool expanded) mutable {
   if(expanded){
    previous=windowState();
    for(auto splitter:splitters)sizes.append(splitter->saveState());
    for(auto panel:panels)if(!panel->isHidden()){visible.append(panel);panel->hide();}
    showFullScreen();
   }else{
    setWindowState(previous);
    for(auto panel:visible)panel->show();
    for(int i=0;i<splitters.size();++i)splitters[i]->restoreState(sizes[i]);
    sizes.clear();visible.clear();
   }
  });
 connect(tabs,&QTabWidget::currentChanged,this,[this]{
  if(tabs->currentWidget()==materialPanel){inspectingGeometryMaterial=false;infoTabs->setCurrentWidget(materialInfo);}
  else if(tabs->currentIndex()==1)inspectingGeometryMaterial=true;
  if(tabs->currentWidget()==tallyPanel)infoTabs->setCurrentWidget(tallyInfo);
  if(tabs->currentWidget()==sourcePanel)infoTabs->setCurrentWidget(sourceInfo);
  refreshInfo();
 });refreshJobActions();setStyleSheet("QMainWindow{background:#eef2f6}QMenuBar,QToolBar{background:#e6edf5}QToolBar{spacing:5px;padding:5px}QTabWidget::pane{border:1px solid #cad4df}QLineEdit,QPlainTextEdit,QListWidget,QTableWidget{background:#fff;selection-background-color:#2677b8}QPushButton{padding:5px}QGroupBox{font-weight:600}");
}
