#pragma once
#include <QtWidgets>
QJsonArray parseConfigurationList(const QString& text);
bool editMaterialConfig(QWidget* parent,QJsonObject& config);
bool editTallyConfig(QWidget* parent,QJsonObject& config);
