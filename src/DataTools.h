#pragma once
#include <QtWidgets>

class DataTools:public QWidget{
    Q_OBJECT
public:
    explicit DataTools(QWidget* parent=nullptr);
    QJsonObject value()const;
    void setValue(const QJsonObject&);
    void showResults(const QString& folder);
signals:
    void changed();
    void taskRequested(QString task);
    void libraryRequested(QString path);
    void cellRequested(int cell);
    void diagnosticPointRequested(QJsonArray xyzCm);
private:
    QComboBox* format;
    QListWidget* files;
    QDoubleSpinBox* temperature;
    QLineEdit *logFile,*restartFile,*companion;
    QTreeWidget* results;
    QPushButton *applyIndex,*locate,*markPoint;
    QString generatedIndex;
};
