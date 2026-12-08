#pragma once
#include <QtCore>
#include <functional>
QJsonObject prepareConversionProbe(const QJsonObject& request,std::function<void(QString,int)> progress);
