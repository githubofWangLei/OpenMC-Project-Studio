#pragma once
#include <QtWidgets>

class SolverTasks : public QWidget {
    Q_OBJECT
public:
    explicit SolverTasks(QWidget *parent=nullptr);
    QJsonObject value() const;
    void setValue(const QJsonObject &value);
    void setDomains(const QJsonObject &config);
    void showResults(const QString &folder);
signals:
    void changed();
    void taskRequested(QString task);
    void statepointRequested(QString path);
private:
    QTabWidget *pages;
    QTableWidget *materialTable, *historyTable, *transferTable, *instanceTable, *metrics;
    QComboBox *instanceCells;
    QListWidget *files;
    QPushButton *useResult, *viewD1s;
    QMap<QString,QWidget*> controls;
    QJsonObject project, defaults, pendingValues;
    QString resultFolder;
    QJsonObject report;
    QFormLayout *page(const QString &title);
    QCheckBox *check(QFormLayout *form, QString key, QString title);
    QLineEdit *pathField(QFormLayout *form, QString key, QString title, QString filter);
    void number(QFormLayout *form, QString key, QString title, double value, bool integer=false, double minimum=0);
    void choice(QFormLayout *form, QString key, QString title, QList<QPair<QString,QString>> choices);
    void vectorField(QFormLayout *form,QString key,QString title,bool integer,double value);
    void runButton(QFormLayout *form,QString text,QString task);
    void appendStep(const QJsonObject &entry,bool selected);
    void appendTransfer(QJsonObject entry={});
    void appendInstance(QJsonObject entry);
    void rebuildMaterials(const QJsonObject &settings);
    QComboBox *materialChoice(int selected, bool optional);
    void setControls(const QJsonObject &value);
};
