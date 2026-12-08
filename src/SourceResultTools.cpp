#include "StudioLanguage.h"
#include "SourceResultTools.h"
#include <cmath>
#include <functional>
#include <limits>

namespace {
class ParticleGraph : public QWidget {
public:
    QJsonArray rows;
    QString projection = "XY";
    std::function<void(int)> onPicked;
    explicit ParticleGraph(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(180);
        setToolTip(uiText("点击粒子点查看记录；三维视图内拖动鼠标可旋转轨迹。"));
    }
    int selected = -1;
protected:
    QList<QPointF> screenPoints;
    QPointF pressed, lastDrag;
    bool dragged = false;
    double azimuth = .65, elevation = .45;
    QPointF coordinates(const QJsonObject& row) const {
        if(projection == "E") return {row["E"].toDouble(),0};
        if(projection == "3D"){
            const double x=row["rx"].toDouble(), y=row["ry"].toDouble(), z=row["rz"].toDouble();
            return {x*std::cos(azimuth)+y*std::sin(azimuth),
                    (-x*std::sin(azimuth)+y*std::cos(azimuth))*std::sin(elevation)+z*std::cos(elevation)};
        }
        return {row["r"+projection.left(1).toLower()].toDouble(),row["r"+projection.right(1).toLower()].toDouble()};
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()==Qt::LeftButton){pressed=lastDrag=e->position();dragged=false;}
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(projection!="3D"||!(e->buttons()&Qt::LeftButton))return;
        if(!dragged&&(e->position()-pressed).manhattanLength()<4)return;
        dragged=true;
        auto delta=e->position()-lastDrag;lastDrag=e->position();
        azimuth+=delta.x()*.012;elevation=qBound(-1.50,elevation+delta.y()*.012,1.50);update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(e->button()!=Qt::LeftButton||dragged||projection=="E")return;
        int closest=-1;double distance=13.;
        for(qsizetype i=0;i<screenPoints.size();++i){
            double d=QLineF(screenPoints[i],e->position()).length();
            if(d<distance){distance=d;closest=int(i);}
        }
        if(closest<0)return;
        selected=closest;update();
        const auto row=rows.at(closest).toObject();
        QToolTip::showText(e->globalPosition().toPoint(),QString(uiText("记录 %1    (%2, %3, %4) cm\n%5 eV    权重 %6"))
                .arg(closest+1).arg(row["rx"].toDouble()).arg(row["ry"].toDouble()).arg(row["rz"].toDouble())
                .arg(row["E"].toDouble()).arg(row["wgt"].toDouble()),this);
        if(onPicked)onPicked(closest);
    }
    void paintEvent(QPaintEvent*) override {
        screenPoints.clear();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF plot = QRectF(rect()).adjusted(65, 20, -15, -32);
        p.fillRect(rect(), palette().base());
        if (rows.isEmpty() || plot.width() < 10 || plot.height() < 10) return;
        const bool hist = projection == "E";
        double xmin = std::numeric_limits<double>::max(), xmax = -xmin, ymin = xmin, ymax = xmax;
        for (const auto row : rows) {
            const auto xy = coordinates(row.toObject());
            const double x = xy.x(), y = xy.y();
            xmin = qMin(xmin, x); xmax = qMax(xmax, x); ymin = qMin(ymin, y); ymax = qMax(ymax, y);
        }
        if (xmin == xmax) { xmin -= .5; xmax += .5; }
        QList<int> bins(32, 0);
        if (hist) {
            for (const auto row : rows) {
                int i = qBound(0, int((row.toObject()["E"].toDouble()-xmin)/(xmax-xmin)*bins.size()), int(bins.size()-1));
                ++bins[i];
            }
            ymin = 0; ymax = *std::max_element(bins.begin(), bins.end());
        }
        if (ymin == ymax) { ymin -= .5; ymax += .5; }
        auto point = [&](double x, double y) {
            return QPointF(plot.left()+(x-xmin)/(xmax-xmin)*plot.width(),
                           plot.bottom()-(y-ymin)/(ymax-ymin)*plot.height());
        };
        p.setPen(palette().mid().color()); p.drawRect(plot);
        p.setPen(palette().text().color());
        p.drawText(QRectF(0,plot.top()-8,60,20), Qt::AlignRight,QString::number(ymax,'g',4));
        p.drawText(QRectF(0,plot.bottom()-12,60,20), Qt::AlignRight,QString::number(ymin,'g',4));
        p.drawText(QRectF(0,0,width(),18),Qt::AlignCenter, hist ? uiText("预览记录数") : projection=="3D"?uiText("三维投影（拖动旋转，cm）"):projection.right(1)+" (cm)");
        p.drawText(QRectF(plot.left(),plot.bottom()+4,plot.width(),20),Qt::AlignLeft,QString::number(xmin,'g',4));
        p.drawText(QRectF(plot.left(),plot.bottom()+4,plot.width(),20),Qt::AlignRight,QString::number(xmax,'g',4));
        p.drawText(QRectF(plot.left(),plot.bottom()+4,plot.width(),20),Qt::AlignCenter,hist ? "E (eV)" : projection=="3D"?uiText("投影坐标 (cm)"):projection.left(1)+" (cm)");
        p.setPen(QPen(QColor("#197699"),1.5));
        if (hist) {
            double w = plot.width()/bins.size();
            for (qsizetype i=0; i<bins.size(); ++i) {
                double h = bins[i]/ymax*plot.height();
                p.fillRect(QRectF(plot.left()+i*w,plot.bottom()-h,qMax(1.,w-1),h),QColor("#197699"));
            }
        } else {
            QString previous;
            QPointF last;
            for (const auto row : rows) {
                auto obj = row.toObject();
                auto name = obj["history"].toString();
                if (!name.isEmpty()) name += "/" + QString::number(obj["branch"].toInt());
                auto xy=coordinates(obj);auto pt=point(xy.x(),xy.y());screenPoints.append(pt);
                if (!name.isEmpty() && previous == name) p.drawLine(last,pt);
                p.drawPoint(pt); last = pt; previous = name;
            }
            if(selected>=0&&selected<screenPoints.size()){
                p.setPen(QPen(QColor("#af500f"),2));p.drawEllipse(screenPoints[selected],4.,4.);
            }
        }
    }
};
QString display(const QJsonValue& v) {
    return v.isString() ? v.toString() : v.isNull() ? QString() : v.toVariant().toString();
}
}

QWidget* SourceResultTools::formPage(const QString& label, QFormLayout*& form) {
    auto pane = new QWidget;
    form = new QFormLayout(pane);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true); scroll->setWidget(pane);
    pages->addTab(scroll,label);
    return pane;
}
QLineEdit* SourceResultTools::entry(QFormLayout* form, QString key, QString label, QString initial) {
    auto e = new QLineEdit(initial); e->setObjectName("sourceTools_"+key);
    edits[key]=e; defaults[key]=initial;
    connect(e,&QLineEdit::textChanged,this,&SourceResultTools::changed);
    form->addRow(label,e); return e;
}
void SourceResultTools::pathEntry(QFormLayout* form, QString key, QString label) {
    auto e=new QLineEdit;
    e->setObjectName("sourceTools_"+key); edits[key]=e;
    connect(e,&QLineEdit::textChanged,this,&SourceResultTools::changed);
    auto row=new QHBoxLayout; auto browse=new QPushButton(uiText("浏览…")); row->addWidget(e,1);row->addWidget(browse);
    connect(browse,&QPushButton::clicked,this,[this,e,label]{
        auto f=QFileDialog::getOpenFileName(this,label,e->text(),uiText("OpenMC HDF5 (*.h5 *.hdf5);;所有文件 (*)"));
        if(!f.isEmpty())e->setText(f);
    }); form->addRow(label,row);
}
QCheckBox* SourceResultTools::toggle(QFormLayout* form, QString key, QString label) {
    auto c=new QCheckBox(label); c->setObjectName("sourceTools_"+key); checks[key]=c;
    connect(c,&QCheckBox::toggled,this,&SourceResultTools::changed);form->addRow(c);return c;
}
void SourceResultTools::action(QFormLayout* form, QString text, QString task) {
    auto button=new QPushButton(text);button->setObjectName(task);
    connect(button,&QPushButton::clicked,this,[this,task]{emit taskRequested(task);});form->addRow(button);
}

SourceResultTools::SourceResultTools(QWidget* parent) : QWidget(parent) {
    auto layout=new QVBoxLayout(this);pages=new QTabWidget;layout->addWidget(pages);
    QFormLayout* form=nullptr;
    formPage(uiText("源项"),form);
    sourceMode=new QComboBox;sourceMode->setObjectName("sourceTools_sourceMode");
    sourceMode->addItem(uiText("工程粒子源"),"project");sourceMode->addItem(uiText("复用 HDF5 粒子库"),"bank");
    sourceMode->addItem(uiText("OpenMC 原生托卡马克源（径向发射剖面）"),"tokamak");
    sourceMode->addItem(uiText("托卡马克热聚变网格源（Fausser 等剖面）"),"plasmaMesh");form->addRow(uiText("输运源"),sourceMode);
    pathEntry(form,"bankPath",uiText("复用粒子库"));
    auto scale=toggle(form,"applyBankFactor",uiText("按原工程每个源粒子归一化（需要同目录的 .h5.json）"));
    scale->setChecked(true);
    scale->setToolTip(uiText("勾选时，OpenMC 保留粒子权重并施加母源归一化因子，输运页填写原工程源率。外部库可取消勾选，此时结果按每条抽样记录计，物理源率需与该定义相符。"));
    tokamakBox=new QWidget;auto tokamak=new QFormLayout(tokamakBox);tokamak->setContentsMargins(0,0,0,0);
    entry(tokamak,"major_radius",uiText("大半径 R₀ (cm)"));entry(tokamak,"minor_radius",uiText("小半径 a (cm)"));
    entry(tokamak,"elongation",uiText("拉长比 κ"),"1");entry(tokamak,"triangularity",uiText("三角形变 δ"),"0");
    entry(tokamak,"shafranov_shift",uiText("Shafranov 位移 (cm)"),"0");entry(tokamak,"vertical_shift",uiText("垂直位移 (cm)"),"0");
    entry(tokamak,"phi_start",uiText("环向起点 (rad)"),"0");entry(tokamak,"phi_extent",uiText("环向跨度 (rad)"),"6.283185307179586");
    entry(tokamak,"r_over_a",uiText("径向网格 r/a"),"0 1");entry(tokamak,"emission_density",uiText("各径向点发射密度"),"1 1");
    entry(tokamak,"tokamakEnergy",uiText("单能中子能量 (eV)"),"14100000");form->addRow(tokamakBox);
    auto* plasmaBox=new QWidget;auto* plasma=new QFormLayout(plasmaBox);plasma->setContentsMargins(0,0,0,0);
    entry(plasma,"plasma_major_radius",uiText("大半径 (cm)"));entry(plasma,"plasma_minor_radius",uiText("小半径 (cm)"));
    entry(plasma,"plasma_elongation",uiText("拉长比"),"1");entry(plasma,"plasma_triangularity",uiText("三角形变"),"0");
    entry(plasma,"plasma_shafranov_factor",uiText("Shafranov 位移参数 (cm)"),"0");
    entry(plasma,"plasma_mode",uiText("约束模式（L、H 或 A）"),"H");entry(plasma,"plasma_pedestal_radius",uiText("台基半径 (cm)"));
    entry(plasma,"plasma_ion_density_centre",uiText("中心离子密度 (m⁻³)"));
    entry(plasma,"plasma_ion_density_pedestal",uiText("台基离子密度 (m⁻³)"));entry(plasma,"plasma_ion_density_separatrix",uiText("分界面离子密度 (m⁻³)"));
    entry(plasma,"plasma_ion_density_peaking_factor",uiText("密度峰化指数"));
    entry(plasma,"plasma_ion_temperature_centre",uiText("中心离子温度 (eV)"));
    entry(plasma,"plasma_ion_temperature_pedestal",uiText("台基离子温度 (eV)"));entry(plasma,"plasma_ion_temperature_separatrix",uiText("分界面离子温度 (eV)"));
    entry(plasma,"plasma_ion_temperature_peaking_factor",uiText("温度峰化指数"));entry(plasma,"plasma_ion_temperature_beta",uiText("温度剖面 β"));
    entry(plasma,"plasma_D",uiText("氘原子分数（其余为氚）"),"0.5");
    entry(plasma,"plasma_start_angle",uiText("环向起点 (rad)"),"0");entry(plasma,"plasma_rotation_angle",uiText("环向跨度 (rad)"),"6.283185307179586");
    entry(plasma,"plasma_mesh",uiText("R 与 Z 网格数"),"32 32");entry(plasma,"plasma_grid",uiText("截面积分网格每轴点数"),"150");
    auto* rate=toggle(plasma,"plasma_use_model_rate",uiText("按热聚变模型计算的中子发射率换算工程量"));rate->setChecked(true);
    rate->setToolTip(uiText("取消后沿用输运页填写的源率（填 0 时按每个源中子显示）。运行目录的 plasma-source.json 列出两种归一化所用的量。"));
    form->addRow(plasmaBox);
    auto updateMode=[this,scale,plasmaBox]{
        const QString mode=sourceMode->currentData().toString();
        plasmaBox->setVisible(mode=="plasmaMesh");tokamakBox->setVisible(mode=="tokamak");edits["bankPath"]->setEnabled(mode=="bank");scale->setEnabled(mode=="bank");
    };
    connect(sourceMode,&QComboBox::currentIndexChanged,this,[this,updateMode]{updateMode();emit changed();});updateMode();
    biasMode=new QComboBox;biasMode->setObjectName("sourceTools_sourceBias");
    biasMode->addItem(uiText("沿用工程采样"),"project");biasMode->addItem(uiText("各源分量等概率，内核校正权重"),"uniform");
    biasMode->addItem(uiText("离散能谱重要性抽样（需内核支持）"),"discreteEnergy");form->addRow(uiText("固定源偏倚"),biasMode);
    auto biasSource=entry(form,"biasSourceIndex",uiText("离散能谱对应的源序号（从 1 起）"),"1");
    auto probabilities=entry(form,"biasProbabilities",uiText("各能量点的抽样概率（与物理谱同序）"));
    auto biasFields=[this,biasSource,probabilities]{
        bool enabled=biasMode->currentData()=="discreteEnergy";biasSource->setEnabled(enabled);probabilities->setEnabled(enabled);
    };
    connect(biasMode,&QComboBox::currentIndexChanged,this,[this,biasFields]{biasFields();emit changed();});biasFields();
    action(form,uiText("检测所选 OpenMC 环境"),"source-capabilities");

    formPage(uiText("记录"),form);
    domainHint=new QLabel;domainHint->setWordWrap(true);form->addRow(domainHint);
    toggle(form,"record",uiText("常规输运时记录表面穿越"));entry(form,"surfaces",uiText("曲面 ID（空格分隔）"));
    crossing=new QComboBox;crossing->addItem(uiText("双向（全部）"),"");crossing->addItem(uiText("离开指定栅元"),"cellfrom");
    crossing->addItem(uiText("进入指定栅元"),"cellto");crossing->addItem(uiText("进入或离开指定栅元"),"cell");
    form->addRow(uiText("穿越方向"),crossing);connect(crossing,&QComboBox::currentIndexChanged,this,&SourceResultTools::changed);
    entry(form,"crossingCell",uiText("方向筛选的栅元 ID"));entry(form,"bankLimit",uiText("粒子记录上限"),"1000000");
    action(form,uiText("运行并记录表面源"),"source-record");
    toggle(form,"tracks",uiText("常规输运时记录指定轨迹"));
    entry(form,"trackIds",uiText("批次 代次 粒子序号（多条用 ; 分隔）"),"1 1 1");
    toggle(form,"collisions",uiText("记录碰撞事件"));entry(form,"collisionCells",uiText("碰撞栅元 ID（留空收集全部）"));
    entry(form,"collisionMT",uiText("碰撞反应 MT（留空收集全部）"));entry(form,"collisionLimit",uiText("碰撞记录上限"),"10000");
    action(form,uiText("运行并记录轨迹 / 碰撞"),"source-tracks");

    formPage(uiText("文件后处理"),form);
    pathEntry(form,"resultPath",uiText("Statepoint / 粒子记录"));
    action(form,uiText("查看粒子位置、能量和轨迹"),"source-inspect");
    action(form,uiText("读取网格 Tally 和过滤器"),"source-mesh-info");
    meshTally=new QComboBox;form->addRow(uiText("文件中的网格 Tally"),meshTally);
    entry(form,"tallyId",uiText("目标 Tally ID"));entry(form,"score",uiText("Score（默认第一项）"));entry(form,"nuclide",uiText("核素（默认第一项）"));
    entry(form,"filterBins",uiText("非网格过滤器分箱序号（从 0 起）"));
    meshSelectors=new QWidget;meshSelectForm=new QFormLayout(meshSelectors);meshSelectForm->setContentsMargins(0,0,0,0);form->addRow(meshSelectors);
    connect(meshTally,&QComboBox::currentIndexChanged,this,[this]{rebuildFilters();});
    action(form,uiText("导出所选分箱的三维 VTK"),"source-mesh-vtk");
    entry(form,"materialId",uiText("虚拟材料 ID（取自本工程材料）"));
    action(form,uiText("导出虚拟材料逐核素响应"),"source-virtual");

    auto view=new QWidget;auto split=new QVBoxLayout(view);resultSummary=new QLabel;resultSummary->setWordWrap(true);split->addWidget(resultSummary);
    resultTabs=new QTabWidget;split->addWidget(resultTabs);
    auto plotPage=new QWidget;auto plotLayout=new QVBoxLayout(plotPage);
    projection=new QComboBox;projection->addItems({"XY","XZ","YZ","3D","E"});projection->setToolTip(uiText("空间投影（cm）或预览样本能量分布（eV）"));
    plotLayout->addWidget(projection);graph=new ParticleGraph;plotLayout->addWidget(graph,1);resultTabs->addTab(plotPage,uiText("粒子投影"));
    connect(projection,&QComboBox::currentTextChanged,this,[this](QString s){static_cast<ParticleGraph*>(graph)->projection=s;graph->update();});
    records=new QTableWidget;records->setEditTriggers(QAbstractItemView::NoEditTriggers);resultTabs->addTab(records,uiText("记录表"));
    static_cast<ParticleGraph*>(graph)->onPicked=[this](int index){records->selectRow(index);records->scrollToItem(records->item(index,0));};
    details=new QPlainTextEdit;details->setReadOnly(true);resultTabs->addTab(details,uiText("分箱与归一化"));
    files=new QListWidget;resultTabs->addTab(files,uiText("产物"));files->setToolTip(uiText("双击 HDF5 进入文件后处理，其他文件使用系统默认程序打开"));
    connect(files,&QListWidget::itemDoubleClicked,this,[this](QListWidgetItem* item){
        const QString path=QDir(resultDirectory).filePath(item->text());
        if(path.endsWith(".h5",Qt::CaseInsensitive)){edits["resultPath"]->setText(path);pages->setCurrentIndex(2);}
        else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    pages->addTab(view,uiText("结果"));
    formPage(uiText("效率比较"),form);
    pathEntry(form,"referenceStatepoint",uiText("参照算例 Statepoint"));
    pathEntry(form,"candidateStatepoint",uiText("对比算例 Statepoint"));
    action(form,uiText("读取两个文件的共同 Tally 和分箱"),"source-efficiency-info");
    efficiencyTally=new QComboBox;efficiencyTally->setObjectName("efficiencyTallySelector");
    form->addRow(uiText("可比较的 Tally"),efficiencyTally);
    entry(form,"efficiencyTallyId","Tally ID");
    entry(form,"efficiencyScore",uiText("计分项（Score）"));entry(form,"efficiencyNuclide",uiText("核素"));
    entry(form,"efficiencyBins",uiText("全部过滤器分箱序号（从 0 起）"));
    auto* endpoint=new QWidget;efficiencySelectForm=new QFormLayout(endpoint);efficiencySelectForm->setContentsMargins(0,0,0,0);
    form->addRow(endpoint);
    connect(efficiencyTally,&QComboBox::currentIndexChanged,this,[this]{rebuildFilters(true);});
    for(const auto& key:{QString("referenceStatepoint"),QString("candidateStatepoint")}){
        connect(edits[key],&QLineEdit::textChanged,this,[this]{efficiencyCatalog={};efficiencyTally->clear();rebuildFilters(true);});
    }
    efficiencyClock=new QComboBox;efficiencyClock->setObjectName("efficiencyClock");
    efficiencyClock->addItem(uiText("模拟阶段墙钟时间（simulation）"),"simulation");
    efficiencyClock->addItem(uiText("粒子输运墙钟时间（transport）"),"transport");form->addRow(uiText("两组使用相同计时"),efficiencyClock);
    connect(efficiencyClock,&QComboBox::currentIndexChanged,this,&SourceResultTools::changed);
    action(form,uiText("比较均值、相对误差、耗时和 FOM"),"source-efficiency");
    setDomains({});
}

QJsonObject SourceResultTools::value() const {
    auto v=extra;v["sourceMode"]=sourceMode->currentData().toString();v["crossing"]=crossing->currentData().toString();
    v["sourceBias"]=biasMode->currentData().toString();
    v["efficiencyClock"]=efficiencyClock->currentData().toString();
    for(auto it=edits.cbegin();it!=edits.cend();++it)v[it.key()]=it.value()->text().trimmed();
    for(auto it=checks.cbegin();it!=checks.cend();++it)v[it.key()]=it.value()->isChecked();
    return v;
}
void SourceResultTools::setValue(const QJsonObject& v) {
    QSignalBlocker block(this);extra=v;
    sourceMode->setCurrentIndex(qMax(0,sourceMode->findData(v["sourceMode"].toString())));
    biasMode->setCurrentIndex(qMax(0,biasMode->findData(v["sourceBias"].toString())));
    efficiencyClock->setCurrentIndex(qMax(0,efficiencyClock->findData(v["efficiencyClock"].toString())));
    crossing->setCurrentIndex(qMax(0,crossing->findData(v["crossing"].toString())));
    for(auto it=edits.begin();it!=edits.end();++it)it.value()->setText(v.contains(it.key())?display(v[it.key()]):defaults.value(it.key()));
    for(auto it=checks.begin();it!=checks.end();++it)it.value()->setChecked(v[it.key()].toBool(it.key()=="applyBankFactor"||it.key()=="plasma_use_model_rate"));
    meshCatalog={};meshTally->clear();rebuildFilters();
    efficiencyCatalog={};efficiencyTally->clear();rebuildFilters(true);
}
void SourceResultTools::setDomains(const QJsonObject& cfg) {
    QStringList ids;
    QXmlStreamReader reader(cfg["geometryXml"].toString());
    while(!reader.atEnd()&&ids.size()<32){reader.readNext();if(reader.isStartElement()&&reader.name()==QStringLiteral("surface"))ids<<reader.attributes().value("id").toString();}
    domainHint->setText(ids.isEmpty() ? uiText("曲面编号可在导出工程的 geometry.xml 中查看。") : uiText("导入几何中的曲面 ID（最多列出 32 个） ")+ids.join(", "));
}
void SourceResultTools::rebuildFilters(bool efficiency) {
    auto* selector=efficiency?efficiencyTally:meshTally;
    auto* form=efficiency?efficiencySelectForm:meshSelectForm;
    auto& spins=efficiency?efficiencyBins:selectedBins;
    const auto& catalog=efficiency?efficiencyCatalog:meshCatalog;
    spins.clear();while(form->rowCount())form->removeRow(0);
    int i=selector->currentIndex();if(i<0||i>=catalog.size())return;
    const auto t=catalog.at(i).toObject();
    edits[efficiency?"efficiencyTallyId":"tallyId"]->setText(QString::number(t["id"].toInt()));
    for(const QString& field:{QString("score"),QString("nuclide")}){
        auto combo=new QComboBox;for(auto item:t[field=="score"?"scores":"nuclides"].toArray())combo->addItem(item.toString());
        const QString key=efficiency?(field=="score"?"efficiencyScore":"efficiencyNuclide"):field;
        form->addRow(field,combo);edits[key]->setText(combo->currentText());
        connect(combo,&QComboBox::currentTextChanged,edits[key],&QLineEdit::setText);
    }
    auto sync=[this,efficiency]{QStringList vals;for(auto* spin:(efficiency?efficiencyBins:selectedBins))vals<<QString::number(spin->value());edits[efficiency?"efficiencyBins":"filterBins"]->setText(vals.join(' '));};
    for(const auto f:t["filters"].toArray()){
        auto o=f.toObject();auto spin=new QSpinBox;spin->setRange(0,qMax(0,o["count"].toInt()-1));spins<<spin;
        auto label=new QLabel;auto labels=o["labels"].toArray();
        auto update=[spin,label,labels]{int index=spin->value();label->setText(index<labels.size()?labels.at(index).toString():QString(uiText("序号 %1")).arg(index));};
        auto row=new QHBoxLayout;row->addWidget(spin);row->addWidget(label,1);
        form->addRow(o["type"].toString()+QString(" #%1").arg(o["id"].toInt()),row);
        connect(spin,&QSpinBox::valueChanged,this,[update,sync]{update();sync();});update();
    }
    sync();
}
void SourceResultTools::showResults(QString folder) {
    if(folder.isEmpty()){
        resultDirectory.clear();files->clear();details->clear();resultSummary->clear();
        records->clear();records->setRowCount(0);records->setColumnCount(0);
        auto* plot=static_cast<ParticleGraph*>(graph);plot->rows={};plot->selected=-1;plot->update();
        return;
    }
    QFile f(QDir(folder).filePath("source-results.json"));if(!f.open(QIODevice::ReadOnly))return;
    auto report=QJsonDocument::fromJson(f.readAll()).object();if(report.isEmpty())return;
    resultDirectory=folder;const auto rows=report.take("rows").toArray();
    files->clear();for(auto item:report["files"].toArray())files->addItem(item.toString());
    if(report.contains("statepoint"))files->addItem(QFileInfo(report["statepoint"].toString()).fileName());
    const auto columns=rows.isEmpty()?QStringList():rows.first().toObject().keys();
    records->clear();records->setColumnCount(columns.size());records->setRowCount(rows.size());records->setHorizontalHeaderLabels(columns);
    for(qsizetype r=0;r<rows.size();++r){const auto row=rows.at(r).toObject();for(qsizetype c=0;c<columns.size();++c)records->setItem(r,c,new QTableWidgetItem(display(row[columns[c]])));}
    auto* plot=static_cast<ParticleGraph*>(graph);plot->rows=rows;plot->selected=-1;graph->update();
    details->setPlainText(QJsonDocument(report).toJson(QJsonDocument::Indented));
    resultSummary->setText(report.contains("count")?QString(uiText("文件记录 %1 条，图表预览 %2 条。")).arg(report["count"].toInteger()).arg(rows.size()):QString(uiText("结果目录  %1")).arg(QDir::toNativeSeparators(folder)));
    if(report["kind"]=="mesh-info"||report["kind"]=="efficiency-info"){
        bool efficiency=report["kind"]=="efficiency-info";
        auto& catalog=efficiency?efficiencyCatalog:meshCatalog;auto* selector=efficiency?efficiencyTally:meshTally;
        catalog=report["tallies"].toArray();QSignalBlocker block(selector);selector->clear();
        for(auto item:catalog){auto t=item.toObject();selector->addItem(QString("#%1  %2").arg(t["id"].toInt()).arg(t["name"].toString()));}
        rebuildFilters(efficiency);pages->setCurrentIndex(catalog.isEmpty()?3:(efficiency?4:2));
        if(catalog.isEmpty()){resultSummary->setText(uiText("没有可比较的 Tally。请查看结果详情中的排除原因。"));resultTabs->setCurrentIndex(2);}
    }else if(report["kind"]=="efficiency"){
        const QStringList keys{"mean","standardError","relativeError","seconds","fomPerSecond","realizations","status"};
        records->setRowCount(2);records->setColumnCount(keys.size());
        records->setHorizontalHeaderLabels({uiText("均值"),uiText("标准误差"),uiText("相对误差"),uiText("耗时 (s)"),"FOM (1/s)",uiText("有效批次"),uiText("状态")});
        records->setVerticalHeaderLabels({uiText("参照"),uiText("对比")});
        for(int r=0;r<2;++r){
            const auto row=report[r==0?"reference":"candidate"].toObject();
            for(int c=0;c<keys.size();++c){
                auto val=row[keys[c]];
                const QString s=val.isDouble()?QString::number(val.toDouble(),'g',9):val.isString()?val.toString():QString("—");
                records->setItem(r,c,new QTableWidgetItem(s));
            }
        }
        records->resizeColumnsToContents();QStringList bins;
        for(auto f:report["selection"].toArray()){auto b=f.toObject();bins<<b["filter"].toString()+"="+b["bin"].toString();}
        const auto ratio=report["candidateOverReference"];
        resultSummary->setText(QString(uiText("Tally #%1  %2 / %3   %4\n计分单位 %5　计时 %6　对比 / 参照 FOM 比值 %7\n%8"))
                .arg(report["tally"].toInt()).arg(report["score"].toString(),report["nuclide"].toString(),bins.join("　"),
                     report["scoreUnit"].toString(),report["clock"].toString(),ratio.isDouble()?QString::number(ratio.toDouble(),'g',6):QString("—"),
                     report["correlation"].toString()));
        pages->setCurrentIndex(3);resultTabs->setCurrentIndex(1);
    }else{
        pages->setCurrentIndex(3);resultTabs->setCurrentIndex(!rows.isEmpty()?0:files->count()?3:2);
    }
}
