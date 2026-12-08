#include "StudioLanguage.h"
#include "MainWindow.h"
#include "GeometryTasks.h"
#include "SolverTasks.h"
#include "SourceResultTools.h"
#include "DataTools.h"
#include "Paths.h"

void MainWindow::buildToolsUi(){
    toolsPage=new QWidget;
    toolsPage->setObjectName("calculationTools");
    auto layout=new QVBoxLayout(toolsPage);
    auto label=new QLabel(uiText("计算工具"));
    QFont font=label->font();
    font.setBold(true);
    label->setFont(font);
    layout->addWidget(label);
    toolGroup=new QComboBox;
    toolGroup->setObjectName("calculationToolGroup");
    toolGroup->addItems({uiText("几何核查与体积"),uiText("求解与活化"),uiText("粒子源与结果"),uiText("核数据与故障诊断")});
    layout->addWidget(toolGroup);
    auto stack=new QStackedWidget;
    layout->addWidget(stack,1);
    geometryTasks=new GeometryTasks;
    solverTasks=new SolverTasks;
    sourceResultTools=new SourceResultTools;
    connect(sourceResultTools,&SourceResultTools::changed,this,[this]{if(!loading)refreshSources();});
    dataTools=new DataTools;
    auto addPage=[this,stack](auto panel){
        using Panel=std::remove_pointer_t<decltype(panel)>;
        auto scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(panel);
        stack->addWidget(scroll);
        connect(panel,&Panel::changed,this,&MainWindow::mark);
        connect(panel,&Panel::taskRequested,this,[this](QString task){
            protect([this,task]{runTask(task);});
        });
    };
    addPage(geometryTasks);addPage(solverTasks);addPage(sourceResultTools);addPage(dataTools);
    tabs->addTab(toolsPage,uiText("计算工具"));
    auto refresh=[this]{
        const auto cfg=toolDomains();
        geometryTasks->setDomains(cfg);
        solverTasks->setDomains(cfg);
        sourceResultTools->setDomains(cfg);
    };
    connect(toolGroup,&QComboBox::currentIndexChanged,stack,&QStackedWidget::setCurrentIndex);
    connect(tabs,&QTabWidget::currentChanged,this,[this,refresh](int){if(!loading&&tabs->currentWidget()==toolsPage)refresh();});
    connect(geometryTasks,&GeometryTasks::volumesReady,this,[this](QJsonObject volumes){
        for(auto it=volumes.begin();it!=volumes.end();++it){
            const auto estimate=it.value().toObject();
            neutronics->addVolume(it.key().toInt(),estimate["volumeCm3"].toDouble(),estimate["stdDevCm3"].toDouble());
        }
        mark();
        statusBar()->showMessage(QString(uiText("已将 %1 个栅元的有效体积填入输运页的体积表")).arg(volumes.size()));
    });
    connect(solverTasks,&SolverTasks::statepointRequested,this,[this](QString path){protect([this,path]{
        readResults(QFileInfo(path).isFile()?path:fromWslPath(path,line("distro")));
    });});
    connect(dataTools,&DataTools::cellRequested,this,&MainWindow::locateCell);
    connect(dataTools,&DataTools::diagnosticPointRequested,this,[this](const QJsonArray& xyzCm){
        if(auto view=findChild<NativeViewport*>())view->setDiagnosticPoint(xyzCm);
    });
    connect(dataTools,&DataTools::libraryRequested,this,[this](QString path){
        fields["crossSections"]->setText(choices["backend"]->currentText()=="WSL"?toWslPath(path):path);
        mark();
    });
}

QJsonObject MainWindow::toolDomains() const{
    QJsonObject cfg=snapshot;
    for(auto it=sourceData.begin();it!=sourceData.end();++it)cfg[it.key()]=it.value();
    cfg["geometryMode"]=choices["geometryMode"]->currentText();
    cfg["materials"]=materialPanel->items();
    cfg["tallies"]=tallyPanel->items();
    cfg["sources"]=sourcePanel->items();
    cfg["world"]=line("world").toDouble();
    QJsonArray center;
    for(auto value:line("worldCenter").split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts))center.append(value.toDouble());
    cfg["worldCenter"]=center;
    cfg["mode"]=choices["mode"]->currentText();
    return cfg;
}

void MainWindow::loadToolOptions(const QJsonObject& cfg){
    geometryTasks->setDomains(cfg);
    solverTasks->setDomains(cfg);
    sourceResultTools->setDomains(cfg);
    geometryTasks->setValue(cfg["geometryTasks"].toObject());
    solverTasks->setValue(cfg["solverTasks"].toObject());
    sourceResultTools->setValue(cfg["sourceResultTools"].toObject());
    dataTools->setValue(cfg["dataTools"].toObject());
    geometryTasks->showResults({});
    solverTasks->showResults({});
    sourceResultTools->showResults({});
    dataTools->showResults({});
}

void MainWindow::saveToolOptions(QJsonObject& cfg) const{
    cfg["geometryTasks"]=geometryTasks->value();
    cfg["solverTasks"]=solverTasks->value();
    cfg["sourceResultTools"]=sourceResultTools->value();
    cfg["dataTools"]=dataTools->value();
}

void MainWindow::showToolResults(QString task,const QString& folder){
    int page;
    if(task.startsWith("kernel-")){page=0;geometryTasks->setDomains(toolDomains());geometryTasks->showResults(folder);}
    else if(task.startsWith("solver-")){page=1;solverTasks->showResults(folder);}
    else if(task.startsWith("source-")){page=2;sourceResultTools->showResults(folder);}
    else if(task.startsWith("data-")){page=3;dataTools->showResults(folder);}
    else return;
    toolGroup->setCurrentIndex(page);
    tabs->setCurrentWidget(toolsPage);
}

