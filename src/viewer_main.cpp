#include "StudioLanguage.h"
#include "ResultsPanel.h"
#include "NativeRuntime.h"
#include "RuntimePicker.h"

int main(int argc,char** argv) {
    configureStudioFontConfig();
    QApplication app(argc,argv);
    app.setOrganizationName("OpenMCStudio");app.setApplicationName("OpenMCResultsViewer");
    StudioLanguage::initialize(app);
    app.setApplicationDisplayName("OpenMC Results Viewer");app.setStyle("Fusion");
    QCommandLineParser parser;parser.setApplicationDescription(uiText("OpenMC 计算结果查看器"));
    parser.addHelpOption();parser.addPositionalArgument("file",uiText("运行目录、Studio 计算结果或 OpenMC 原始输出"),"[file]");
    parser.addOption(QCommandLineOption("smoke-test","Check the visible window and localized controls, then exit."));
    parser.process(app);
    QMainWindow window;
    window.setWindowTitle(uiText("OpenMC Results Viewer · 计算结果"));window.resize(1080,730);
    auto results=new ResultsPanel;window.setCentralWidget(results);
    QSettings prefs;
#ifdef Q_OS_WIN
    bool useWsl=prefs.value("wsl",true).toBool();
    QString distro=prefs.value("distro","Ubuntu-24.04").toString();
    QString interpreter=prefs.value("python","python3").toString();
#else
    bool useWsl=false;QString distro;QString interpreter=prefs.value("python","python3").toString();
#endif
    if(qEnvironmentVariableIsSet("OPENMC_VIEWER_BACKEND")){
        useWsl=qEnvironmentVariable("OPENMC_VIEWER_BACKEND")=="WSL";
        distro=qEnvironmentVariable("OPENMC_VIEWER_DISTRO");
        interpreter=qEnvironmentVariable("OPENMC_VIEWER_PYTHON");
    }
    auto apply=[&]{results->setRuntime(useWsl,distro,interpreter);};
    apply();
    auto file=window.menuBar()->addMenu(uiText("文件"));
    auto open=[&]{
        auto path=QFileDialog::getOpenFileName(&window,uiText("打开计算结果"),prefs.value("lastDirectory").toString(),ResultsPanel::fileFilter());
        if(!path.isEmpty()){prefs.setValue("lastDirectory",QFileInfo(path).absolutePath());results->openFile(path);}
    };
    file->addAction(uiText("打开计算结果…"),QKeySequence::Open,&window,open);
    QObject::connect(results,&ResultsPanel::openRequested,&window,open);
    QObject::connect(results,&ResultsPanel::openPathRequested,&window,[&](const QString& path){
        prefs.setValue("lastDirectory",path);results->openFile(path);
    });
    file->addAction(uiText("退出"),QKeySequence::Quit,&window,&QWidget::close);
    auto env=window.menuBar()->addMenu(uiText("读取环境"));
#ifdef Q_OS_WIN
    env->addAction(uiText("选择已安装的 WSL OpenMC 环境…"),&window,[&]{
        auto choice=chooseInstalledRuntime(&window);if(choice.size()!=3)return;
        useWsl=true;distro=choice[0];interpreter=choice[1];apply();
        prefs.setValue("wsl",true);prefs.setValue("distro",distro);prefs.setValue("python",interpreter);
        window.statusBar()->showMessage(uiText("下次读取使用 ")+distro+" · "+interpreter);
    });
#endif
    env->addAction(uiText("选择本机 OpenMC Python…"),&window,[&]{
        auto path=QFileDialog::getOpenFileName(&window,uiText("选择可导入 openmc 的 Python 解释器"));
        if(path.isEmpty())return;useWsl=false;interpreter=path;apply();
        prefs.setValue("wsl",false);prefs.setValue("python",path);window.statusBar()->showMessage(uiText("下次读取使用 ")+path);
    });
    auto help=window.menuBar()->addMenu(uiText("帮助"));
    help->addAction(uiText("使用说明书"),&window,[] { StudioLanguage::openGuide(); });
    StudioLanguage::addMenu(window);
    window.show();
    if(parser.isSet("smoke-test")) {
        QTimer::singleShot(200,&window,[&window]{
            const bool en=StudioLanguage::english();
            auto button=window.findChild<QPushButton*>("openResults");
            auto mode=window.findChild<QComboBox*>("resultMode");
            bool ok=window.isVisible() && window.findChild<QMenu*>("languageMenu") && button && mode;
            if(ok) {
                const int index=mode->findData("divide");
                mode->setCurrentIndex(index);
                ok=index>=0 && button->text()==(en?"Open Results…":"打开计算结果…")
                    && mode->currentData()=="divide"
                    && mode->currentText()==(en?"Normalized value ÷ reference in same units":"工程量 ÷ 同单位参考值");
            }
            QCoreApplication::exit(ok?0:2);
        });
    }
    const auto paths=parser.positionalArguments();if(!paths.isEmpty())results->openFile(paths.first());
    return app.exec();
}

