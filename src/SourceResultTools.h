#pragma once
#include <QtWidgets>

class SourceResultTools : public QWidget {
    Q_OBJECT
public:
    explicit SourceResultTools(QWidget* parent = nullptr);
    QJsonObject value() const;
    QString transportSourceMode()const{return sourceMode->currentData().toString();}
    void setValue(const QJsonObject& value);
    void setDomains(const QJsonObject& cfg);
    void showResults(QString folder);
signals:
    void changed();
    void taskRequested(QString task);
private:
    QWidget* formPage(const QString& label, QFormLayout*& form);
    QLineEdit* entry(QFormLayout* form, QString key, QString label, QString initial = {});
    void pathEntry(QFormLayout* form, QString key, QString label);
    QCheckBox* toggle(QFormLayout* form, QString key, QString label);
    void action(QFormLayout* form, QString text, QString task);
    void rebuildFilters(bool efficiency = false);
    QTabWidget* pages;
    QComboBox *sourceMode, *biasMode, *crossing, *meshTally, *projection, *efficiencyTally, *efficiencyClock;
    QTabWidget* resultTabs;
    QMap<QString, QLineEdit*> edits;
    QMap<QString, QCheckBox*> checks;
    QMap<QString, QString> defaults;
    QWidget *tokamakBox, *meshSelectors;
    QFormLayout *meshSelectForm, *efficiencySelectForm;
    QList<QSpinBox*> selectedBins, efficiencyBins;
    QTableWidget* records;
    QPlainTextEdit* details;
    QListWidget* files;
    QWidget* graph;
    QLabel *domainHint, *resultSummary;
    QJsonArray meshCatalog, efficiencyCatalog;
    QString resultDirectory;
    QJsonObject extra;
};
