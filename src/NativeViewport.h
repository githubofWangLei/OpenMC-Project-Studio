#pragma once
#include "CadModel.h"
#include "SourcePreview.h"
#include <QtWidgets>
#include <SelectMgr_EntityOwner.hxx>
class NativeViewport:public QWidget {
 Q_OBJECT
public:
 explicit NativeViewport(QWidget* parent=nullptr);
 ~NativeViewport();
 void setScene(const QVector<CadBody>& scene,QJsonArray worldBounds,bool worldVisible=true);
 void setPreparationProgress(std::function<void(QString,int,int)> callback){preparationProgress=std::move(callback);}
 void setCsgDisplay(const QJsonObject& display,bool redraw=true);
 void setCsgMaterial(const QSet<QString>& ids,int material);
 void setCsgVisible(const QStringList& ids,bool visible);
 QJsonObject csgDisplayStats()const;
 void colorByMaterial(bool on);
 void setSelectionMode(QString mode);
 void selectIds(QStringList ids);
 QStringList selectedIds()const;
 QVector<TopoDS_Shape> selectedShapes()const;
 void fit();
 void setView(QString orientation,bool selectedOnly=false);
 QJsonObject cameraState()const;
 void setSourcePreview(SourcePreview preview,bool visible);
 int displayedSourceCount()const;
 int displayedDirectionGroupCount()const;
 void rebuildSources();
 void setGridVisible(bool enabled);
 void setOriginVisible(bool enabled);
 void setDiagnosticPoint(const QJsonArray& xyzCm);
 void startEdit(QString tool,double value,gp_Vec axis,gp_Pnt anchor);
 void setEditFeedback(QString text,bool valid);
 void stopEdit();
 double currentEditValue();
 void showPreview(const TopoDS_Shape& shape);
 QJsonObject selectionInfo()const;
 QJsonObject selectionPreviewInfo()const;
 QImage renderedImage()const;
 QImage viewImage(QSize pixels,bool transparent)const;
 bool saveViewImage(const QString& path,const QByteArray& format,QSize size,bool transparent,QString& error)const;
 void chooseViewImage();
 void selectAllSimilar();
 void selectBodies();
 void selectComponent();
 void clearSelection();
 QJsonObject secondarySelectionInfo()const;
signals:
 void sourcePicked(int row,int xmlOrdinal);
 void sourceActivated(int row,int xmlOrdinal);
 void fullScreenRequested(bool enabled);
 void editValueChanged(double value);
 void editAccepted();void editCancelled();void deleteRequested();
 void selectionChanged(QStringList ids);
 void secondarySelectionChanged();
 void contextRequested(QPoint globalPosition);
 void message(QString text);
protected:
 QPaintEngine* paintEngine()const override;
 void paintEvent(QPaintEvent*)override;
 void showEvent(QShowEvent*)override;
 void resizeEvent(QResizeEvent*)override;
 void mousePressEvent(QMouseEvent*)override;
 void mouseMoveEvent(QMouseEvent*)override;
 void mouseReleaseEvent(QMouseEvent*)override;
 void mouseDoubleClickEvent(QMouseEvent*)override;
 void wheelEvent(QWheelEvent*)override;
 void keyPressEvent(QKeyEvent*)override;
 void keyReleaseEvent(QKeyEvent*)override;
 bool event(QEvent*)override;
private:
 struct Impl;std::unique_ptr<Impl> d;
 std::function<void(QString,int,int)> preparationProgress;
 void initialize();
 void renderScene();
 void activateSelectionMode();
 void rebuildAnnotations();
 void positionOverlays();
 void updateAnchoredLabels();
 void updateRectangle(QPoint current);
 void selectRectangle(QPoint end,Qt::KeyboardModifiers modifiers,bool preview=false);
 void beginRectanglePreview();
 void cancelRectanglePreview();
 void applySelectedIds(const QStringList& ids,bool redraw=true);
 void collectSelectedIds();
 void clickSelection(QPoint point,Qt::KeyboardModifiers modifiers,int count);
 void querySelection(QPoint point,int direction);
 void drawSecondary(const QVector<Handle(SelectMgr_EntityOwner)>& owners);
 QVector<Handle(SelectMgr_EntityOwner)> smartRectangleHits(const QVector<Handle(SelectMgr_EntityOwner)>& hits)const;
 QVector<Handle(SelectMgr_EntityOwner)> mergeSelection(QVector<Handle(SelectMgr_EntityOwner)> base,const QVector<Handle(SelectMgr_EntityOwner)>& hits,Qt::KeyboardModifiers modifiers)const;
 void installOwners(const QVector<Handle(SelectMgr_EntityOwner)>& owners);
 QVector<Handle(SelectMgr_EntityOwner)> ownersForShapes(const Handle(SelectMgr_EntityOwner)& seed,const QVector<TopoDS_Shape>& shapes)const;
 QRectF projectedBounds(const TopoDS_Shape& shape)const;
public:
 QPoint projectPoint(const gp_Pnt& point)const;
};
