#pragma once
#include <QtCore>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>

struct SourceGraphic {
 QString name;
 TopoDS_Shape shape; // CAD coordinates in mm
 QVector<gp_Dir> directions;
 int sourceRow=-1;
 int xmlOrdinal=-1;
};
struct SourcePreview {
 QVector<SourceGraphic> graphics;
 QStringList notes;
};
SourcePreview buildSourcePreview(const QJsonArray& sources);
