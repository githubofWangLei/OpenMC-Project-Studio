#pragma once
#include <QtCore>
namespace XmlImport {
QJsonObject read(const QString& path);
QString geometry(const QString& path);
QString resolveFiles(const QString& xml,const QString& baseDirectory);
}
