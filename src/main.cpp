#include "MainWindow.h"
#include "StudioAppearance.h"
#include "StudioLanguage.h"
#include "NativeRuntime.h"

int main(int argc,char** argv){
#ifdef Q_OS_LINUX
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM","xcb");
#endif
    configureStudioFontConfig();
    QApplication app(argc,argv);
    configureStudioOcctResources();
    QCoreApplication::setOrganizationName("OpenMCStudio");
    QCoreApplication::setApplicationName("OpenMCStudio");
    StudioLanguage::initialize(app);
    app.setApplicationDisplayName(StudioAppearance::name());
    app.setApplicationVersion(StudioAppearance::version());
    app.setWindowIcon(StudioAppearance::icon("world"));
    app.setStyle("Fusion");
#ifdef Q_OS_WIN
    app.setFont(QFont("Microsoft YaHei UI",10));
#endif
    MainWindow window;
    window.show();
    const auto arguments=app.arguments();
    const bool checkViewport=arguments.contains("--smoke-test-viewport");
    if(checkViewport || arguments.contains("--smoke-test")){
        auto viewport=window.findChild<NativeViewport*>();
        if(viewport)QObject::connect(viewport,&NativeViewport::message,&window,[](const QString& text){qInfo().noquote()<<text;});
        auto poll=new QTimer(&window);
        QElapsedTimer deadline;deadline.start();
        QObject::connect(poll,&QTimer::timeout,&window,[&window,poll,checkViewport,viewport,deadline]{
            const bool en=StudioLanguage::english();
            const auto action=window.findChild<QAction*>("action_preflight");
            const auto choice=window.findChild<QComboBox*>("neutronics_workflow");
            const int index=choice?choice->findData("r2s"):-1;
            const QString actionText=action?action->text():QString();
            const QString workflowText=index>=0?choice->itemText(index):QString();
            const bool menu=window.findChild<QMenu*>("languageMenu")!=nullptr;
            const bool labels=actionText==(en?"Preflight Check":"运行前检查")
                && workflowText==(en?"R2S shutdown-photon transport":"R2S 停机光子输运");
            const bool camera=viewport&&!viewport->cameraState().isEmpty();
            const bool pixels=checkViewport&&camera&&!viewport->renderedImage().isNull();
            const bool ok=window.isVisible()&&menu&&labels&&(!checkViewport||pixels);
            if(!ok&&deadline.elapsed()<12000)return;
            poll->stop();
            qInfo()<<"smoke visible"<<window.isVisible()<<"menu"<<menu<<"action"<<actionText
                   <<"workflow"<<workflowText<<"camera"<<camera<<"pixels"<<pixels<<"platform"<<QGuiApplication::platformName();
            QCoreApplication::exit(ok?0:2);
        });
        poll->start(250);
    } else if(arguments.size()>1)window.open(arguments.at(1));
    return app.exec();
}
