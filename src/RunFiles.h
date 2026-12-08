#pragma once
#include <QtCore>
void prepareToolPaths(QJsonObject& cfg);
QString restoreCadVolumeMaterials(QJsonObject& project);
void exportDrivers(const QDir& folder,bool plasma=false);
void writeRunFiles(const QString& folder,QJsonObject cfg,std::function<void(QString,int,int)> progress={},const QJsonObject& editableCad={},const QString& task={});
