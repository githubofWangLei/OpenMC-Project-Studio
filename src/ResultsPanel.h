#pragma once
#include <QtWidgets>
class ResultPlot;
class MeshExplorer;
class RawResultsView;

class ResultsPanel : public QWidget {
    Q_OBJECT
public:
    explicit ResultsPanel(QWidget* parent=nullptr);
    ~ResultsPanel() override;
    static QString fileFilter();
    QString currentFile() const { return inputFile; }
    void setRuntime(bool wsl, QString distro, QString interpreter);
    void openFile(const QString& path);
    void load(QString directory);
    void loadWorkflow(QString directory);
    void exportFile(const QString& filename);
signals:
    void openRequested();
    void openPathRequested(const QString& path);
    void cellSelected(int id);
    void dataReady();
    void exportFinished(const QString& path);
private:
    QTemporaryDir scripts;
    QProcess* worker=nullptr;
    bool useWsl=false, workerWsl=false;
    QString distro, python, directory, inputFile, errors, pendingExport;
    int sequence=0;
    QJsonArray fields;
    QJsonObject activationReport;
    QComboBox *tally,*score,*nuclide,*filterBin,*mode,*plane,*photonTime,*activationCell,*activationMetric;
    QLineEdit* reference;
    QSpinBox *layer,*page;
    QCheckBox* cut;
    QPushButton *saveButton,*folderButton,*d1sButton;
    QTableWidget *table,*activationTable;
    QPlainTextEdit *details,*readable;
    MeshExplorer* mesh;
    RawResultsView* rawView;
    QStackedWidget* charts;
    QString gridKey,currentSource;
    int rawSequence=0;
    bool initialView=true;
    QJsonObject metadata;
    void updateMetadata(QJsonObject row={});
    QString fieldKey() const;
    QLabel *summary,*sliceInfo,*status,*stageLabel;
    ResultPlot *plot,*activationGraph;
    QWidget* stageBox;
    QTabWidget* views;
    void stopWorker();
    void startFile(const QString& path);
    void clearData();
    void refreshTallies();
    void refreshFields();
    void setGeometryRange();
    void requestPage();
    void send(QJsonObject request);
    void reply(const QJsonObject& message);
    void refreshActivation();
    void clearWorkflow();
    QJsonObject field() const;
};
