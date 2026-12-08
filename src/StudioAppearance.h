#pragma once
#include <QtWidgets>
#include <cmath>
namespace StudioAppearance {
inline QString name(){return "OpenMC Project Studio";}
inline QString version(){return "0.23.0";}
inline QColor materialColor(int id){if(id<=0)return QColor("#a3afbc");return QColor::fromHsvF(std::fmod(id*.61803398875,1.),.48,.86);}
QIcon icon(QString type,QColor color={});
QString category(const QJsonObject& value,bool material);
}
