#pragma once
#include <TopoDS_Shape.hxx>
#include <QVector>

namespace SelectionTopology {
QVector<TopoDS_Shape> elements(const TopoDS_Shape& body, TopAbs_ShapeEnum type);
QVector<TopoDS_Shape> path(const TopoDS_Shape& body, const TopoDS_Shape& first, const TopoDS_Shape& last);
QVector<QVector<TopoDS_Shape>> loops(const TopoDS_Shape& body, const TopoDS_Shape& seed);
}
