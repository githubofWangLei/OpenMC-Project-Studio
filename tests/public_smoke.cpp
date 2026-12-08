#include <QtTest>
#include "MainWindow.h"
#include "NeutronicsPanel.h"
#include "RunFiles.h"
#include "StudioLanguage.h"

class PublicReleaseTest : public QObject {
    Q_OBJECT

private slots:
    void bilingualControls() {
        const auto expected=qEnvironmentVariable("OPENMC_TEST_EXPECT_LANGUAGE");
        if(expected.isEmpty()) {
            QTemporaryDir profile;
            QVERIFY(profile.isValid());
            // The first launch forces English. The next two read only the
            // preference written by the preceding launch's actual language menu.
            int launch=0;
            for(const QString& language:{"en","zh_CN","en"}) {
                QProcess child;
                auto env=QProcessEnvironment::systemEnvironment();
                env.insert("QT_QPA_PLATFORM","offscreen");
                env.insert("OPENMC_STUDIO_SETTINGS_DIR",profile.path());
                env.insert("OPENMC_TEST_EXPECT_LANGUAGE",language);
                if(launch++==0)env.insert("OPENMC_STUDIO_LANGUAGE","en");
                else env.remove("OPENMC_STUDIO_LANGUAGE");
                child.setProcessEnvironment(env);
                child.setWorkingDirectory(profile.path());
                child.setProcessChannelMode(QProcess::MergedChannels);
                child.start(QCoreApplication::applicationFilePath(),{"bilingualControls"});
                QVERIFY2(child.waitForFinished(25000),qPrintable(child.errorString()));
                const QByteArray output=child.readAll();
                QVERIFY2(child.exitStatus()==QProcess::NormalExit && child.exitCode()==0,output.constData());
            }
            return;
        }

        QVERIFY(!qEnvironmentVariableIsEmpty("OPENMC_STUDIO_SETTINGS_DIR"));
        StudioLanguage::initialize(*qApp);
        const bool en=expected=="en";
        QCOMPARE(StudioLanguage::english(),en);
        MainWindow window;
        window.show();
        auto preflight=window.findChild<QAction*>("action_preflight");
        QVERIFY(preflight);
        QCOMPARE(preflight->text(),en?QString("Preflight Check"):QString("运行前检查"));
        auto guide=window.findChild<QAction*>("action_userGuide");
        QVERIFY(guide);
        QCOMPARE(guide->text(),en?QString("User Guide"):QString("使用说明书"));
        auto workflow=window.findChild<QComboBox*>("neutronics_workflow");
        QVERIFY(workflow);
        workflow->setCurrentIndex(workflow->findData("r2s"));
        QCOMPARE(workflow->currentData().toString(),QString("r2s"));
        QCOMPARE(workflow->currentText(),en?QString("R2S shutdown-photon transport"):QString("R2S 停机光子输运"));

        auto sourcePanel=window.findChild<LibraryPanel*>("sourcesPanel");
        QVERIFY(sourcePanel);
        QPushButton* createSource=nullptr;
        for(auto button:sourcePanel->findChildren<QPushButton*>())
            if(button->text()==(en?"Custom Source…":"自由定义源…"))createSource=button;
        QVERIFY(createSource);
        bool sourceDialog=false;
        QTimer::singleShot(0,[&]{
            auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if(!dialog)return;
            for(auto combo:dialog->findChildren<QComboBox*>()) {
                const int disk=combo->findData("disk");
                if(disk<0)continue;
                combo->setCurrentIndex(disk);
                sourceDialog=combo->currentData()=="disk" && combo->currentText()==(en?"Disk surface source (XY)":"圆盘面源（XY）");
            }
            dialog->reject();
        });
        createSource->click();
        QVERIFY(sourceDialog);

        auto tallyPanel=window.findChild<LibraryPanel*>("talliesPanel");
        QVERIFY(tallyPanel);
        tallyPanel->addTemplate(0);
        const int row=tallyPanel->items().size()-1;
        const auto original=tallyPanel->items().at(row).toObject();
        QCOMPARE(original["filters"].toArray().first().toObject()["type"].toString(),QString("mesh"));
        bool tallyDialog=false;
        QTimer::singleShot(0,[&]{
            auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if(!dialog)return;
            tallyDialog=dialog->windowTitle()==(en?"Tally Configuration":"Tally配置");
            dialog->reject();
        });
        tallyPanel->editItem(row);
        QVERIFY(tallyDialog);
        QCOMPARE(tallyPanel->items().at(row).toObject(),original);
        auto action=window.findChild<QAction*>(en?"language_zh_CN":"language_en");
        QVERIFY(action);
        QTimer::singleShot(0,[]{
            if(auto box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))box->accept();
        });
        action->trigger();
        const QDir directory(qEnvironmentVariable("OPENMC_STUDIO_SETTINGS_DIR"));
        QSettings saved(directory.filePath("language.ini"),QSettings::IniFormat);
        QCOMPARE(saved.value("ui/language").toString(),en?QString("zh_CN"):QString("en"));
    }

    void workspaceOpens() {
        MainWindow window;
        QVERIFY(window.findChild<NeutronicsPanel*>());
        QVERIFY(window.findChild<QTabWidget*>("varianceCategories"));
        QVERIFY(window.menuBar()->actions().size() >= 7);
    }

    void exportExample() {
        QFile example("examples/water-sphere.omcp");
        QVERIFY(example.open(QIODevice::ReadOnly));
        const auto project = QJsonDocument::fromJson(example.readAll()).object();
        QCOMPARE(project.value("materials").toArray().size(), 1);
        QTemporaryDir destination;
        QVERIFY(destination.isValid());
        writeRunFiles(destination.path(), project);
        for (const QString name : {"project.omcp", "model.py", "solver_tasks.py", "activation_groups.py"})
            QVERIFY2(QFileInfo::exists(destination.filePath(name)), qPrintable(name));
    }

    void importStepInWorker() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString step = QFileInfo("examples/heat-exchanger.step").absoluteFilePath();
        QVERIFY(QFileInfo::exists(step));
        QFile request(directory.filePath("request.json"));
        QVERIFY(request.open(QIODevice::WriteOnly));
        request.write(QJsonDocument(QJsonObject{{"path", step}, {"nonce", "test"}}).toJson());
        request.close();
        const QString result = directory.filePath("result.json");
        const QString worker = QCoreApplication::applicationDirPath() + "/OpenMCGeometryWorker";
        QProcess child;
        child.start(worker, {request.fileName(), result});
        QVERIFY2(child.waitForFinished(90000), qPrintable(child.errorString()));
        QFile response(result);
        QVERIFY(response.open(QIODevice::ReadOnly));
        const auto json = QJsonDocument::fromJson(response.readAll()).object();
        QVERIFY2(json["ok"].toBool(), qPrintable(json["error"].toString()));
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(json["bodies"].toArray().size() >= 9);
    }
};

QTEST_MAIN(PublicReleaseTest)
#include "public_smoke.moc"
