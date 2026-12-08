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
        QTimer::singleShot(350,&window,[&window,checkViewport]{
            const bool en=StudioLanguage::english();
            const auto action=window.findChild<QAction*>("action_preflight");
            const auto choice=window.findChild<QComboBox*>("neutronics_workflow");
            bool ok=window.isVisible() && window.findChild<QMenu*>("languageMenu") && action && choice;
            if(ok) {
                const int index=choice->findData("r2s");
                ok=index>=0 && action->text()==(en?"Preflight Check":"运行前检查")
                    && choice->itemText(index)==(en?"R2S shutdown-photon transport":"R2S 停机光子输运");
            }
            if(checkViewport) {
                const auto viewport=window.findChild<NativeViewport*>();
                ok=ok && viewport && !viewport->cameraState().isEmpty() && !viewport->renderedImage().isNull();
            }
            QCoreApplication::exit(ok?0:2);
        });
    } else if(arguments.size()>1)window.open(arguments.at(1));
    return app.exec();
}
