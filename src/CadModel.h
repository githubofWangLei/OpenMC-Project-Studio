#pragma once
#include <QtCore>
#include <QColor>
#include <functional>
#include <TopoDS_Shape.hxx>
struct CadBody {QJsonObject data;TopoDS_Shape shape;mutable TopoDS_Shape describedShape;mutable QJsonObject geometryDescription;mutable QString serializedBrep;TopoDS_Shape preparedMeshShape;mutable TopoDS_Shape boundedShape;mutable QJsonArray cachedBounds;};
namespace CadModel {
void assignDisplayColors(QVector<CadBody>& bodies);
QJsonObject describe(const CadBody& body,bool withBrep=true);
QVector<CadBody> readStep(const QString& path,int firstId,std::function<void(QString,int)> progress={},QJsonArray* assembly=nullptr);
void primeDescription(CadBody& body,const QJsonObject& description);
TopoDS_Shape fromBrep(const QString& base64);
QString toBrep(const TopoDS_Shape& shape,bool withTriangles=false);
TopoDS_Shape primitive(const QString& type,const QJsonArray& dimensions,const QJsonArray& position);
TopoDS_Shape fromCsg(const QJsonObject& csg,double radiusMM=10000);
QVector<CadBody> fromXml(const QString& xml,double radiusCM,int limit,QJsonObject& report,bool editable=false);
QJsonArray bounds(const TopoDS_Shape& shape,double scale=1.);
QJsonArray bounds(const CadBody& body,double scale=1.);
TopoDS_Shape fromMesh(const QJsonArray& vertices,const QJsonArray& triangles);
TopoDS_Shape directEdit(const TopoDS_Shape& body,const QVector<TopoDS_Shape>& selected,const QString& tool,double value);
TopoDS_Shape removeFaces(const TopoDS_Shape& body,const QVector<TopoDS_Shape>& selected);
QString overlapDescription(const QJsonObject& overlap);
QJsonArray overlapBodies(const QJsonObject& check);
QJsonObject interference(const QVector<CadBody>& bodies,std::function<void(QString,int,int)> progress={},bool stopOnDefect=false);
QJsonObject placement(const TopoDS_Shape& shape);
}
