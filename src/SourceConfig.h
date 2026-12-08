#pragma once
#include <QtWidgets>
QJsonObject sourceSpatialPreset(const QString& kind,QJsonArray position,QJsonArray lower,QJsonArray upper,double radius,double height);
bool editSourceConfig(QWidget* parent,QJsonObject& value);
QJsonArray sourcesFromXml(const QString& text,const QString& name);
QJsonArray importSourceConfig(const QString& path);
QJsonObject legacyPointSource(const QJsonObject& configuration);
