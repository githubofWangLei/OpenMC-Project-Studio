#pragma once
#include <QtWidgets>

bool editMaterialRecipe(QWidget* parent,const QJsonArray& materials,QJsonObject& material);
bool editTransportOptions(QWidget* parent,QJsonObject& options);
bool editGeometryStructure(QWidget* parent,QString& xml,const QJsonArray& materials);
bool editDagmcMaterials(QWidget* parent,QJsonObject& overrides,const QJsonArray& mapping,const QJsonArray& materials);
