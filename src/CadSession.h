#pragma once
#include "NativeViewport.h"
// The legacy class name is retained for .omcp/API migration. Rendering and
// modeling now execute directly in this process through OpenCASCADE.
class CadSession:public QWidget {
 Q_OBJECT
public:
 explicit CadSession(QWidget* parent=nullptr);
 bool start(const QString& compatibilityPython={});
 bool ready()const{return true;}
 QJsonObject call(QJsonObject request);
 QJsonObject snapshot()const;
 static QVector<CadBody> decodeProjectBodies(const QJsonArray& rows,const std::function<void(QString,int,int)>& progress={});
 QJsonObject loadDocument(const QJsonObject& request,const QVector<CadBody>* prepared=nullptr);
 void setLoadProgress(std::function<void(QString,int,int)> callback){view->setPreparationProgress(std::move(callback));}
 bool updateCsgMaterials(const QStringList& ids,int material,const QString& geometryHash);
 void setCsgDisplay(QJsonObject display);
 QJsonObject csgDisplayData()const{return csgDisplay;}
 const QVector<CadBody>& scene()const{return bodies;}
 void select(QStringList ids){view->selectIds(ids);}
 QStringList selectedIds()const{return view->selectedIds();}
 void setMaterial(const QStringList& ids,int material);
 void setVisible(const QStringList& ids,bool visible);
 void colorByMaterial(bool on){view->colorByMaterial(on);}
 QJsonObject selectionInfo()const{return view->selectionInfo();}
 QJsonArray worldBounds()const;
 bool isWorldVisible()const{return worldVisible;}
 void beginDirectEdit(QString tool);
 void updateEditPreview(double value);
 void finishDirectEdit(bool commit);
 bool isEditing()const{return !editTool.isEmpty();}
 void setCompatibilityPython(QString value){python=value;}
signals:
 void fullScreenRequested(bool enabled);
 void deleteRequested();void directEditCommitted();
 void connected();void modified();void displayChanged();void materialsChanged(QStringList ids,int material);
 void selectionChanged(QStringList ids);void contextRequested(QPoint point);void output(QString text);
private:
 struct GeometryState { QVector<CadBody> bodies; QJsonArray assembly; };
 NativeViewport* view;QVector<CadBody> bodies;QList<GeometryState> undoStack,redoStack;
 bool worldVisible=true;bool importBusy=false;
 mutable QJsonArray displayWorld{-500,-500,-500,500,500,500};
 QString editTool;int editBody=-1;TopoDS_Shape editBase,editCandidate;QVector<TopoDS_Shape> editTopology;double editValue=0;bool editValid=false;QTimer previewTimer;
 QString python;QByteArray legacyDocument;QJsonObject reconstruction;int nextId=1;
 QJsonObject csgDisplay;QJsonArray cadAssembly;
 void updateScene(bool fit=false);void remember();
 QJsonObject deleteObjects(const QStringList& bodyIds,const QStringList& nodeIds);
 QJsonObject bridge(QString operation,QJsonObject request);
 QJsonObject execute(QJsonObject request);
};
