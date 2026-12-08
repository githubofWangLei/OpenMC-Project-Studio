#include <QtTest>
#include "MainWindow.h"
#include "NeutronicsPanel.h"
#include "RunFiles.h"

class PublicReleaseTest : public QObject {
    Q_OBJECT

private slots:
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
