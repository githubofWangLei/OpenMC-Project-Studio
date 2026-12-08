#pragma once
#include "CadModel.h"
class QWidget;
namespace CadImport {
struct Result { QVector<CadBody> bodies; QJsonObject report; QJsonArray assembly; };
Result read(const QString& path,int firstId,QWidget* parent);
}
