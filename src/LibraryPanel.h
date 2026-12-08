#pragma once
#include <QtWidgets>
// Templates never become project objects until explicitly added. Imported XML
// is retained verbatim alongside summaries, including advanced OpenMC fields.
class LibraryPanel:public QWidget {
 Q_OBJECT
public:
 explicit LibraryPanel(QString kind,QString catalog,QWidget* parent=nullptr);
 QJsonArray items()const{return used;}
 QJsonObject displayedItem()const{return displayed;}
 void setItems(QJsonArray values);
 void merge(QJsonArray values);
 void addTemplate(int index);
 void createMaterial();
 void selectItem(int row);
 void editItem(int row);
 void removeSelected();
 void clear();
 void importFile(const QString& path);
signals:
 void changed();
 void selected(QJsonObject);
private:
 QString kind;
 QJsonArray catalog,used;
 QJsonObject displayed;
 QTreeWidget *libraryList,*usedList;
 QPlainTextEdit* details;
 void refresh(int index=-1);
 void showDetails(QJsonObject);
 void edit();
};
