#pragma once
#include <QtWidgets>
#include <optional>
class NeutronicsPanel:public QWidget {
 Q_OBJECT
public:
 explicit NeutronicsPanel(QWidget* parent=nullptr);
 void prependRunPage(QWidget* page);
 QJsonObject value()const;
 void setValue(const QJsonObject& value);
 void setGeneratedWindowReport(const QString& path);
 void applyStageWindowReport(const QString& path);
 void addVolume(int cell,double volume,std::optional<double> standardError=std::nullopt);
signals:
 void changed();
 void responseRequested(QJsonObject response);
 void taskRequested(QString task);
 void selectionRequested();
private:
 QTabWidget* tabs;
 QJsonObject defaultUi;
 QMap<QString,QLineEdit*> entries;
 QMap<QString,QComboBox*> choices;
 QTableWidget *volumes,*history;
 QTableWidget* photonWindowSteps=nullptr;
 QPushButton* useGeneratedWindows=nullptr;
 QString generatedWindowReport;
 QLineEdit* entry(QFormLayout*,QString,QString,QString={});
 QComboBox* choice(QFormLayout*,QString,QString,QList<QPair<QString,QString>>);
 void appendStep(const QJsonObject& row,bool selected);
 void buildActivationGroups(QFormLayout* form);
 QJsonValue activationGroups() const;
 void setActivationGroups(const QJsonValue& value);
 void addResponse();
 void buildVariancePages(QFormLayout*);
 void buildWorkflowWindow(QFormLayout*,const QString& key);
 void buildStageWindows(QFormLayout*);
 void setPhotonWindowSteps(const QJsonArray&);
 QJsonArray photonSteps()const;
};
