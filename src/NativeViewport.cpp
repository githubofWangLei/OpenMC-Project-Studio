#ifdef _WIN32
#include <qt_windows.h>
#endif
#include "StudioLanguage.h"
#include "NativeViewport.h"
#include "StudioAppearance.h"
#include "SelectionTopology.h"
#include <StdSelect_BRepOwner.hxx>
#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_Point.hxx>
#include <QImageWriter>
#include <QScopeGuard>
#include <algorithm>
#include <array>
#include <Geom_CartesianPoint.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Aspect_DisplayConnection.hxx>
#ifdef Q_OS_MACOS
#include <Cocoa_Window.hxx>
#include <Aspect_GraphicDeviceDefinitionError.hxx>
#include <OpenGl_Caps.hxx>
#elif defined(Q_OS_LINUX)
#include <Xw_Window.hxx>
#else
#include <Aspect_NeutralWindow.hxx>
#endif
#include <V3d_Viewer.hxx>
#include <V3d_View.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_PointAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <Standard_Failure.hxx>
#include <cmath>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <Graphic3d_ZLayerId.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <AIS_Trihedron.hxx>
#include <AIS_TextLabel.hxx>
#include <Geom_Axis2Placement.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <Font_FontMgr.hxx>
#include <Font_SystemFont.hxx>
#include <AIS_RubberBand.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS_Vertex.hxx>
#include <Poly_Triangulation.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <TopExp_Explorer.hxx>
#include <QtEndian>
#include <Image_PixMap.hxx>
#include <AIS_Triangulation.hxx>
#include <Select3D_SensitiveTriangulation.hxx>
#include <SelectMgr_Selection.hxx>
namespace {
// Keep fractional alpha at the display's physical resolution. Qt's regular
// child backing store cannot composite on the native OCCT window.
class GlyphButton final : public QToolButton {
public:
 explicit GlyphButton(QWidget* parent):QToolButton(parent){
  setAttribute(Qt::WA_NativeWindow);setAttribute(Qt::WA_NoSystemBackground);
  setFocusPolicy(Qt::NoFocus);setCursor(Qt::PointingHandCursor);
  setFixedSize(26,26);setIconSize(QSize(20,20));
 }
 void setArtwork(const QString& file){
  original=QImage(file).convertToFormat(QImage::Format_ARGB32_Premultiplied);
  defaultAction()->setIcon(QIcon(QPixmap::fromImage(original)));
  updateGlyph();
 }
 void updateGlyph(){
  if(original.isNull())return;
  const qreal ratio=devicePixelRatioF();
  QImage layer((size()*ratio),QImage::Format_ARGB32_Premultiplied);layer.fill(Qt::transparent);
  QPainter painter(&layer);painter.setRenderHint(QPainter::SmoothPixmapTransform);
  const int side=qRound(iconSize().width()*ratio);
  const QRect target((layer.width()-side)/2,(layer.height()-side)/2,side,side);
  // Scale the source alpha in one pass at the monitor's physical resolution.
  painter.drawImage(target.topLeft(),original.scaled(target.size(),Qt::KeepAspectRatio,Qt::SmoothTransformation));
  painter.end();
#ifdef Q_OS_WIN
  auto hwnd=reinterpret_cast<HWND>(winId());
  auto style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
  if(!(style&WS_EX_LAYERED))SetWindowLongPtrW(hwnd,GWL_EXSTYLE,style|WS_EX_LAYERED);
  BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth=layer.width();info.bmiHeader.biHeight=-layer.height();
  info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
  HDC dc=CreateCompatibleDC(nullptr);void* bits=nullptr;
  HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
  if(bitmap&&bits){
   memcpy(bits,layer.constBits(),layer.sizeInBytes());auto previous=SelectObject(dc,bitmap);
   SIZE sizePx{layer.width(),layer.height()};POINT origin{};BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
   layered=UpdateLayeredWindow(hwnd,nullptr,nullptr,&sizePx,dc,&origin,0,&blend,ULW_ALPHA);
   SelectObject(dc,previous);
  }
  if(bitmap)DeleteObject(bitmap);DeleteDC(dc);
  if(layered){clearMask();return;}
#endif
  // Backends without a layered native child still keep all exterior pixels clear.
  QImage logical=layer.scaled(size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
  QRegion region;for(int y=0;y<height();++y)for(int x=0;x<width();++x)
   if(qAlpha(logical.pixel(x,y))>0)region+=QRect(x,y,1,1);
  setMask(region);fallback=layer;fallback.setDevicePixelRatio(ratio);update();
 }
protected:
 void paintEvent(QPaintEvent*)override{
  if(layered)return;
  QPainter painter(this);painter.fillRect(rect(),QColor("#f4f8fb"));painter.drawImage(QPoint(),fallback);
 }
 void showEvent(QShowEvent* e)override{QToolButton::showEvent(e);updateGlyph();}
 bool event(QEvent* e)override{if(e->type()==QEvent::DevicePixelRatioChange)updateGlyph();return QToolButton::event(e);}
private:
 bool layered=false;QImage original,fallback;
};
class CsgMeshObject:public AIS_Triangulation {
public: explicit CsgMeshObject(const Handle(Poly_Triangulation)& mesh):AIS_Triangulation(mesh){}
protected: void ComputeSelection(const Handle(SelectMgr_Selection)& selection,const Standard_Integer) override {
 Handle(SelectMgr_EntityOwner) owner=new SelectMgr_EntityOwner(this,5);
 selection->Add(new Select3D_SensitiveTriangulation(owner,GetTriangulation(),TopLoc_Location(),true));
 }
};
using Owners = QVector<Handle(SelectMgr_EntityOwner)>;
Handle(SelectMgr_EntityOwner) wholeShapeOwner(const Handle(AIS_Shape)& object) {
    auto owner=object->GlobalSelOwner();
    // Wireframe world objects only activate edge picking and may not yet have
    // a native global owner. Keep a real owner attached to the world object.
    if(owner.IsNull())owner=new StdSelect_BRepOwner(object->Shape(),object,5,false);
    return owner;
}
Owners currentOwners(const Handle(AIS_InteractiveContext)& context) {
    Owners result;
    for(context->InitSelected();context->MoreSelected();context->NextSelected())result.append(context->SelectedOwner());
    return result;
}
bool sameOwner(const Handle(SelectMgr_EntityOwner)& a,const Handle(SelectMgr_EntityOwner)& b) {
    if(a==b)return true;
    if(a.IsNull()||b.IsNull()||a->Selectable()!=b->Selectable())return false;
    auto sa=Handle(StdSelect_BRepOwner)::DownCast(a),sb=Handle(StdSelect_BRepOwner)::DownCast(b);
    return !sa.IsNull()&&!sb.IsNull()&&sa->Shape().IsSame(sb->Shape());
}
Owners mergeOwners(Owners base,const Owners& hits,Qt::KeyboardModifiers modifiers) {
    if(!(modifiers&(Qt::ControlModifier|Qt::ShiftModifier)))return hits;
    for(auto hit:hits) {
        int found=-1;for(int i=0;i<base.size();++i)if(sameOwner(base[i],hit)){found=i;break;}
        if(found<0)base.append(hit);
        else if(modifiers&Qt::ControlModifier)base.removeAt(found);
    }
    return base;
}
struct CsgVisual {QString id;int material;Handle(AIS_Triangulation) object;Bnd_Box bounds;bool visible=true;};
}
struct NativeViewport::Impl {Handle(V3d_Viewer) viewer;Handle(V3d_View) view;Handle(AIS_InteractiveContext) context;QVector<Handle(AIS_Shape)> objects;Handle(AIS_Shape) world;QVector<CadBody> scene;QVector<CsgVisual> csg;QJsonArray bounds;Bnd_Box annotationBounds,sourceBounds;SourcePreview sourcePreview;bool sourcesVisible=true;QVector<Handle(AIS_InteractiveObject)> sourceObjects,sourceArrows;QHash<const SelectMgr_SelectableObject*,int> sourceIndices;bool initialized=false,materials=false,drag=false,doubleClicked=false;QString mode="auto";QStringList ids;bool worldVisible=true,boxTracking=false;Handle(AIS_RubberBand) rubberBand;bool grid=false,origin=false,editing=false,editDragging=false;QVector<Handle(AIS_InteractiveObject)> annotations;QVector<QPair<QLabel*,gp_Pnt>> anchoredLabels;Handle(AIS_Shape) preview;QLabel* hint;QFrame* editor;QLabel* feedback;QDoubleSpinBox* number;QPoint editDown;double editStart=0,unitsPerPixel=1;QPointF screenAxis{0,-1};QPoint down,last;
 Handle(AIS_Point) diagnosticPoint;
 // AIS holds provisional highlights during the gesture; public selection
 // getters expose the committed snapshot until the left button is released.
 bool boxPreview=false;QJsonObject boxPreviewTypes;int boxPreviewElements=0;QStringList boxBaseIds,boxPreviewIds;
 QVector<Handle(SelectMgr_EntityOwner)> boxBaseOwners;
 QVector<TopoDS_Shape> boxBaseShapes;QJsonObject boxBaseInfo;
 GlyphButton *fullScreenButton=nullptr,*cameraButton=nullptr,*pressedOverlay=nullptr;
 QHash<quintptr,QRectF> boxExtents;QLabel* boxStatus=nullptr;
 Owners secondaryOwners;
 QVector<Handle(AIS_InteractiveObject)> secondaryVisuals;
 bool boxSecondary=false,tripleClick=false,queryActive=false;
 QPoint doublePoint,queryPoint;Qt::KeyboardModifiers doubleModifiers=Qt::NoModifier;
 QElapsedTimer doubleTimer,clickTimer;
 Owners clickBase;QPoint clickPoint;Qt::KeyboardModifiers clickModifiers=Qt::NoModifier;bool clickSecondary=false;
 Handle(SelectMgr_EntityOwner) anchor,secondaryAnchor,loopSeed;
 int loopIndex=0;

};
NativeViewport::NativeViewport(QWidget* parent):QWidget(parent),d(new Impl){setObjectName("nativeOcctViewport");setMinimumSize(350,300);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);setAttribute(Qt::WA_NativeWindow);setAttribute(Qt::WA_PaintOnScreen);setAttribute(Qt::WA_NoSystemBackground);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
 auto fullScreen=new QAction(this);
 fullScreen->setObjectName("cadFullScreenAction");fullScreen->setCheckable(true);
 fullScreen->setShortcut(QKeySequence(Qt::Key_F11));addAction(fullScreen);
 auto updateIcon=[this,fullScreen](bool expanded){
  const QString label=expanded?uiText("退出几何全屏"):uiText("几何全屏");
  fullScreen->setText(label);fullScreen->setToolTip(label+" (F11)");
  d->fullScreenButton->setArtwork(expanded?":/data/icons/cad-collapse.png":":/data/icons/cad-expand.png");
 };
 d->fullScreenButton=new GlyphButton(this);
 d->fullScreenButton->setObjectName("cadFullScreenButton");
 d->fullScreenButton->setDefaultAction(fullScreen);
 updateIcon(false);
 connect(fullScreen,&QAction::toggled,this,[this,updateIcon](bool enabled){
  updateIcon(enabled);emit fullScreenRequested(enabled);
 });
 auto capture=new QAction(uiText("保存 CAD 图片"),this);
 capture->setObjectName("cadSaveImageAction");capture->setToolTip(uiText("保存当前 CAD 视图为图片"));
 d->cameraButton=new GlyphButton(this);d->cameraButton->setObjectName("cadSaveImageButton");
 d->cameraButton->setDefaultAction(capture);d->cameraButton->setArtwork(":/data/icons/cad-camera.png");
 connect(capture,&QAction::triggered,this,&NativeViewport::chooseViewImage);
 d->hint=new QLabel(uiText("智能选择点/边/面/体 · 双击选环/相切面 · 三击选体\n左→右全包 · 右→左相交 · Ctrl切换 / Shift追加\nCtrl+滚轮查询 · Alt辅助选择 · 中键旋转 · 滚轮缩放"),this);d->hint->setObjectName("viewportHint");d->hint->setAlignment(Qt::AlignRight|Qt::AlignVCenter);d->hint->setAttribute(Qt::WA_TransparentForMouseEvents);d->hint->setAutoFillBackground(true);{auto font=d->hint->font();font.setPointSize(9);d->hint->setFont(font);auto palette=d->hint->palette();palette.setColor(QPalette::WindowText,QColor("#40556b"));d->hint->setPalette(palette);}
 d->boxStatus=new QLabel(this);d->boxStatus->setObjectName("rectanglePreviewStatus");d->boxStatus->setAttribute(Qt::WA_TransparentForMouseEvents);d->boxStatus->setAutoFillBackground(true);d->boxStatus->setMargin(6);{auto palette=d->boxStatus->palette();palette.setColor(QPalette::Window,QColor("#edf5fc"));palette.setColor(QPalette::WindowText,QColor("#254765"));d->boxStatus->setPalette(palette);}d->boxStatus->move(12,12);d->boxStatus->hide();
 d->editor=new QFrame(this);d->editor->setObjectName("directEditPanel");d->editor->setStyleSheet("QFrame#directEditPanel{background:#f5f9fc;border:1px solid #6f9bbd;border-radius:5px}QLabel{border:0;color:#254765}");auto layout=new QVBoxLayout(d->editor);d->feedback=new QLabel;d->feedback->setWordWrap(true);layout->addWidget(d->feedback);d->number=new QDoubleSpinBox;d->number->setObjectName("directEditValue");d->number->setRange(-1e6,1e6);d->number->setDecimals(3);d->number->setSuffix(" mm");d->number->setKeyboardTracking(false);layout->addWidget(d->number);auto row=new QHBoxLayout;auto apply=new QPushButton(uiText("应用"));apply->setObjectName("directEditApply");auto cancel=new QPushButton(uiText("取消"));row->addWidget(apply);row->addWidget(cancel);layout->addLayout(row);auto text=new QLabel(uiText("拖动调整；空格输入数值；Enter应用 / Esc取消"));layout->addWidget(text);connect(d->number,&QDoubleSpinBox::valueChanged,this,&NativeViewport::editValueChanged);connect(apply,&QPushButton::clicked,this,&NativeViewport::editAccepted);connect(cancel,&QPushButton::clicked,this,&NativeViewport::editCancelled);auto accept=new QShortcut(QKeySequence(Qt::Key_Return),d->editor);accept->setContext(Qt::WidgetWithChildrenShortcut);connect(accept,&QShortcut::activated,this,&NativeViewport::editAccepted);auto escape=new QShortcut(QKeySequence(Qt::Key_Escape),d->editor);escape->setContext(Qt::WidgetWithChildrenShortcut);connect(escape,&QShortcut::activated,this,&NativeViewport::editCancelled);d->editor->hide();positionOverlays();}
NativeViewport::~NativeViewport(){if(!d->view.IsNull())d->view->Remove();}
QPaintEngine* NativeViewport::paintEngine()const{return nullptr;}
void NativeViewport::showEvent(QShowEvent* event){QWidget::showEvent(event);QTimer::singleShot(0,this,[this]{try{const bool first=!d->initialized;initialize();if(d->initialized){d->view->MustBeResized();d->view->Redraw();if(first)emit message(uiText("OpenCASCADE原生视窗已初始化"));}}catch(const Standard_Failure& error){emit message(QString(uiText("OpenCASCADE显示初始化失败：%1")).arg(error.GetMessageString()));}});}
void NativeViewport::initialize(){if(d->initialized||qEnvironmentVariable("QT_QPA_PLATFORM")=="offscreen")return;Handle(Aspect_DisplayConnection) display=new Aspect_DisplayConnection;Handle(OpenGl_GraphicDriver) driver=new OpenGl_GraphicDriver(display);d->viewer=new V3d_Viewer(driver);d->viewer->SetDefaultLights();d->viewer->SetLightOn();d->context=new AIS_InteractiveContext(d->viewer);d->context->SetToHilightSelected(false);
 for(auto type:{Prs3d_TypeOfHighlight_Selected,Prs3d_TypeOfHighlight_LocalSelected,Prs3d_TypeOfHighlight_Dynamic,Prs3d_TypeOfHighlight_LocalDynamic}){auto style=d->context->HighlightStyle(type);bool selected=type==Prs3d_TypeOfHighlight_Selected||type==Prs3d_TypeOfHighlight_LocalSelected;auto color=selected?Quantity_Color(1.,.55,.05,Quantity_TOC_RGB):Quantity_Color(.05,.85,1.,Quantity_TOC_RGB);style->SetColor(color);style->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_O_POINT,color,selected?4.:3.));style->SetDisplayMode(AIS_Shaded);style->SetTransparency(selected?.15:.45);style->SetLineAspect(new Prs3d_LineAspect(color,Aspect_TOL_SOLID,selected?4.:2.));style->SetWireAspect(new Prs3d_LineAspect(color,Aspect_TOL_SOLID,selected?4.:2.));style->SetFaceBoundaryDraw(true);style->SetFaceBoundaryAspect(new Prs3d_LineAspect(color,Aspect_TOL_SOLID,selected?3.:2.));}
 d->view=d->viewer->CreateView();
#ifdef Q_OS_MACOS
 Handle(Aspect_Window) window=new Cocoa_Window(reinterpret_cast<NSView*>(winId()));
#elif defined(Q_OS_LINUX)
 Handle(Aspect_Window) window=new Xw_Window(display, static_cast<Aspect_Drawable>(winId()));
#else
 Handle(Aspect_NeutralWindow) window=new Aspect_NeutralWindow;
 window->SetNativeHandle((Aspect_Drawable)winId());
 window->SetSize(qRound(width()*devicePixelRatioF()),qRound(height()*devicePixelRatioF()));
#endif
#ifdef Q_OS_MACOS
 // A virtual display can provide Apple's software renderer without an accelerated pixel format.
 try {
  d->view->SetWindow(window);
 } catch (const Aspect_GraphicDeviceDefinitionError& failure) {
  qWarning() << "OCCT accelerated Cocoa context unavailable:" << failure.GetMessageString();
  driver->ChangeOptions().contextNoAccel=true;
  d->view->SetWindow(window);
 }
#else
 d->view->SetWindow(window);
#endif
 d->view->SetBgGradientColors(Quantity_Color(.92,.95,.98,Quantity_TOC_RGB),Quantity_Color(.72,.80,.88,Quantity_TOC_RGB),Aspect_GFM_VER,false);d->view->SetProj(V3d_XposYnegZpos);d->view->SetShadingModel(Graphic3d_TOSM_FRAGMENT);d->context->SetDisplayMode(AIS_Shaded,false);d->view->TriedronDisplay(Aspect_TOTP_LEFT_LOWER,Quantity_NOC_GRAY35,.085,V3d_ZBUFFER);d->initialized=true;renderScene();fit();}
void NativeViewport::setCsgDisplay(const QJsonObject& display,bool redraw){cancelRectanglePreview();
 QVector<CsgVisual> candidate;
 if(!display.isEmpty()){
  QByteArray compressed;if(display.contains("payloadFile")){QFile file(display["payloadFile"].toString());if(!file.open(QIODevice::ReadOnly)||file.size()>256*1024*1024)throw std::runtime_error(uiText("无法读取CSG曲面显示缓存"));compressed=file.readAll();auto expected=display["payloadSha256"].toString();if(!expected.isEmpty()&&QString::fromLatin1(QCryptographicHash::hash(compressed,QCryptographicHash::Sha256).toHex())!=expected)throw std::runtime_error(uiText("CSG曲面缓存校验失败"));}else compressed=QByteArray::fromBase64(display["payload"].toString().toLatin1());
  if(compressed.size()<5||compressed.size()>256*1024*1024)throw std::runtime_error(uiText("CSG显示缓存大小无效"));
  quint32 size=qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(compressed.constData()));if(size>1024*1024*1024)throw std::runtime_error(uiText("CSG显示缓存超限"));
  auto bytes=qUncompress(compressed);if(bytes.size()!=size)throw std::runtime_error(uiText("CSG显示缓存损坏"));QDataStream stream(bytes);stream.setByteOrder(QDataStream::LittleEndian);stream.setFloatingPointPrecision(QDataStream::SinglePrecision);char magic[8];stream.readRawData(magic,8);if(QByteArray(magic,8)!="CSGMESH1")throw std::runtime_error(uiText("未知CSG显示缓存"));quint32 count;stream>>count;if(count>100000)throw std::runtime_error(uiText("CSG显示分组超限"));
  const auto overrides=display["cellMaterialOverrides"].toObject();auto hidden=display["hiddenCells"].toArray();for(quint32 i=0;i<count;++i){qint32 cell,material;quint32 nodes,triangles;stream>>cell>>material>>nodes>>triangles;if(!nodes||!triangles||nodes>5000000||triangles>5000000||qint64(nodes+triangles)*12>bytes.size())throw std::runtime_error(uiText("CSG显示网格超限"));Handle(Poly_Triangulation) mesh=new Poly_Triangulation(nodes,triangles,false);CsgVisual visual;visual.id="CSG_"+QString::number(cell);visual.material=overrides[visual.id].toInt(material);visual.visible=!hidden.contains(visual.id);
   for(quint32 n=1;n<=nodes;++n){float x,y,z;stream>>x>>y>>z;if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))throw std::runtime_error(uiText("CSG坐标无效"));gp_Pnt p(x,y,z);mesh->SetNode(n,p);visual.bounds.Add(p);}
   for(quint32 n=1;n<=triangles;++n){qint32 a,b,c;stream>>a>>b>>c;if(a<0||b<0||c<0||a>=int(nodes)||b>=int(nodes)||c>=int(nodes))throw std::runtime_error(uiText("CSG三角形索引无效"));mesh->SetTriangle(n,Poly_Triangle(a+1,b+1,c+1));}
   mesh->ComputeNormals();visual.object=new CsgMeshObject(mesh);candidate.append(visual);if(preparationProgress)preparationProgress(uiText("读取 CSG 曲面网格"),i+1,count);
  }
  if(stream.status()!=QDataStream::Ok||!stream.atEnd())throw std::runtime_error(uiText("CSG显示缓存不完整"));
 }
 d->csg=candidate;d->ids.clear();d->hint->setText(display.isEmpty()?uiText("智能选择点/边/面/体 · 双击选环/相切面 · 三击选体\n左→右全包 · 右→左相交 · Ctrl切换 / Shift追加\nCtrl+滚轮查询 · Alt辅助选择 · 中键旋转 · 滚轮缩放"):display["engine"]=="boundary-v3"?QString(uiText("CSG逐曲面重建 · %1个实例 · 非CAD实体\n单击选栅元 · Ctrl+滚轮查询 · Alt辅助选择 · 中键旋转 · 滚轮缩放")).arg(display["renderedInstances"].toInt()):QString(uiText("CSG旧版体素显示 · %1³\n可在几何页刷新为逐曲面重建")).arg(display["resolution"].toInt()));positionOverlays();if(redraw&&d->initialized){renderScene();fit();}
}
void NativeViewport::setCsgMaterial(const QSet<QString>& ids,int material){
 const auto swatch=StudioAppearance::materialColor(material);
 for(auto& mesh:d->csg)if(ids.contains(mesh.id)){
  mesh.material=material;
  if(d->initialized&&d->materials&&mesh.visible){
   mesh.object->Attributes()->ShadingAspect()->SetColor(Quantity_Color(swatch.redF(),swatch.greenF(),swatch.blueF(),Quantity_TOC_RGB));
   d->context->Redisplay(mesh.object,false);
  }
 }
 if(d->initialized&&d->materials)d->context->UpdateCurrentViewer();
}
void NativeViewport::setCsgVisible(const QStringList& ids,bool visible){for(auto& mesh:d->csg)if(ids.contains(mesh.id))mesh.visible=visible;}
QJsonObject NativeViewport::csgDisplayStats()const{int triangles=0;QSet<QString> cells,visible;for(auto& mesh:d->csg){cells.insert(mesh.id);if(mesh.visible)visible.insert(mesh.id);triangles+=mesh.object->GetTriangulation()->NbTriangles();}return {{"cells",cells.size()},{"instances",d->csg.size()},{"visible",visible.size()},{"triangles",triangles}};}
void NativeViewport::setScene(const QVector<CadBody>& scene,QJsonArray bounds,bool worldVisible){d->scene=scene;CadModel::assignDisplayColors(d->scene);d->bounds=bounds;d->worldVisible=worldVisible;if(d->initialized)renderScene();else update();}
void NativeViewport::renderScene(){if(!d->initialized)return;cancelRectanglePreview();d->secondaryOwners.clear();d->secondaryVisuals.clear();d->anchor.Nullify();d->secondaryAnchor.Nullify();d->loopSeed.Nullify();d->queryActive=false;d->doubleTimer.invalidate();d->clickTimer.invalidate();d->clickBase.clear();auto selected=d->ids;QList<int> pickedSources;
 for(auto owner:currentOwners(d->context)){int index=d->sourceIndices.value(owner->Selectable().get(),-1);if(index>=0)pickedSources<<index;}
 d->context->RemoveAll(false);d->rubberBand.Nullify();d->boxTracking=false;d->annotations.clear();d->preview.Nullify();d->objects.clear();for(const auto& b:d->scene){Handle(AIS_Shape) object=new AIS_Shape(b.shape);if(!b.preparedMeshShape.IsNull()&&b.preparedMeshShape.IsEqual(b.shape))object->Attributes()->SetAutoTriangulation(false);object->Attributes()->SetFaceBoundaryDraw(true);object->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_NOC_GRAY35,Aspect_TOL_SOLID,1.));QColor color=d->materials?StudioAppearance::materialColor(b.data["material"].toInt()):QColor(b.data["displayColor"].toString(b.data["cadColor"].toString("#7da9c7")));object->SetMaterial(Graphic3d_NOM_PLASTIC);object->SetColor(Quantity_Color(color.redF(),color.greenF(),color.blueF(),Quantity_TOC_RGB));if(b.data["visible"].toBool(true))d->context->Display(object,AIS_Shaded,0,false);d->objects.append(object);if(preparationProgress)preparationProgress(uiText("创建几何显示"),d->objects.size(),d->scene.size());}
 int displayedGroups=0;for(auto& mesh:d->csg){auto color=d->materials?StudioAppearance::materialColor(mesh.material):QColor("#7da9c7");Handle(Prs3d_ShadingAspect) shading=new Prs3d_ShadingAspect;shading->SetMaterial(Graphic3d_NOM_PLASTIC);shading->SetColor(Quantity_Color(color.redF(),color.greenF(),color.blueF(),Quantity_TOC_RGB));mesh.object->Attributes()->SetShadingAspect(shading);for(bool dynamic:{false,true}){Handle(Prs3d_Drawer) style=new Prs3d_Drawer;style->SetLink(d->context->DefaultDrawer());style->SetDisplayMode(0);auto highlight=dynamic?Quantity_Color(.05,.85,1.,Quantity_TOC_RGB):Quantity_Color(1.,.55,.05,Quantity_TOC_RGB);style->SetColor(highlight);style->SetShadingAspect(new Prs3d_ShadingAspect);style->ShadingAspect()->SetColor(highlight);if(dynamic)mesh.object->SetDynamicHilightAttributes(style);else mesh.object->SetHilightAttributes(style);}mesh.object->SetToUpdate();if(mesh.visible)d->context->Display(mesh.object,0,0,false);if(preparationProgress)preparationProgress(uiText("创建 CSG 几何显示"),++displayedGroups,d->csg.size());}
 if(d->bounds.size()==6){auto a=d->bounds;auto shape=BRepPrimAPI_MakeBox(gp_Pnt(a[0].toDouble(),a[1].toDouble(),a[2].toDouble()),a[3].toDouble()-a[0].toDouble(),a[4].toDouble()-a[1].toDouble(),a[5].toDouble()-a[2].toDouble()).Shape();d->world=new AIS_Shape(shape);d->world->SetColor(Quantity_Color(.39,.55,.63,Quantity_TOC_RGB));d->world->SetDisplayMode(AIS_WireFrame);for(bool dynamic:{false,true}){Handle(Prs3d_Drawer) style=new Prs3d_Drawer;style->SetLink(d->context->DefaultDrawer());auto color=dynamic?Quantity_Color(.05,.85,1.,Quantity_TOC_RGB):Quantity_Color(1.,.55,.05,Quantity_TOC_RGB);style->SetColor(color);style->SetDisplayMode(AIS_WireFrame);style->SetLineAspect(new Prs3d_LineAspect(color,Aspect_TOL_SOLID,2.5));style->SetWireAspect(new Prs3d_LineAspect(color,Aspect_TOL_SOLID,2.5));if(dynamic)d->world->SetDynamicHilightAttributes(style);else d->world->SetHilightAttributes(style);}if(d->worldVisible)d->context->Display(d->world,AIS_WireFrame,AIS_Shape::SelectionMode(TopAbs_EDGE),false);}
 d->sourceArrows.clear();d->sourceObjects.clear();rebuildSources();rebuildAnnotations();activateSelectionMode();applySelectedIds(selected,false);
 for(int index:pickedSources)if(index<d->sourceObjects.size())d->context->AddOrRemoveSelected(d->sourceObjects[index],false);
 d->context->HilightSelected(false);d->view->ZFitAll();d->view->Redraw();}
void NativeViewport::colorByMaterial(bool on){if(d->materials==on)return;d->materials=on;if(d->initialized)renderScene();}
void NativeViewport::activateSelectionMode(){
 if(!d->initialized)return;
 d->context->SetPixelTolerance(qMax(3,qRound(5*devicePixelRatioF())));
 for(int i=0;i<d->objects.size();++i){
  if(preparationProgress)preparationProgress(uiText("建立智能选择索引"),i+1,d->objects.size());d->context->Deactivate(d->objects[i]);if(!d->scene[i].data["visible"].toBool(true))continue;
  auto activate=[&](int selection){d->context->SetSelectionModeActive(d->objects[i],selection,true,AIS_SelectionModesConcurrency_Multiple);};
  if(d->mode=="auto"){activate(AIS_Shape::SelectionMode(TopAbs_FACE));activate(AIS_Shape::SelectionMode(TopAbs_EDGE));activate(AIS_Shape::SelectionMode(TopAbs_VERTEX));}
  else activate(d->mode=="face"?AIS_Shape::SelectionMode(TopAbs_FACE):d->mode=="edge"?AIS_Shape::SelectionMode(TopAbs_EDGE):d->mode=="vertex"?AIS_Shape::SelectionMode(TopAbs_VERTEX):0);
 }
 if(!d->world.IsNull()){d->context->Deactivate(d->world);if(d->worldVisible)d->context->Activate(d->world,AIS_Shape::SelectionMode(TopAbs_EDGE),false);}

}
void NativeViewport::setSelectionMode(QString mode){cancelRectanglePreview();d->anchor.Nullify();d->secondaryAnchor.Nullify();d->loopSeed.Nullify();d->queryActive=false;d->doubleTimer.invalidate();d->clickTimer.invalidate();d->clickBase.clear();d->mode=mode;d->ids.clear();if(d->initialized){d->context->ClearSelected(false);activateSelectionMode();d->view->Redraw();}emit selectionChanged({});}
QStringList NativeViewport::selectedIds()const{return d->ids;}
void NativeViewport::selectIds(QStringList ids){cancelRectanglePreview();applySelectedIds(ids);}
void NativeViewport::applySelectedIds(const QStringList& ids,bool redraw){d->ids=ids;if(!d->initialized)return;d->context->ClearSelected(false);for(int i=0;i<d->scene.size();++i)if(ids.contains(d->scene[i].data["id"].toString())&&d->scene[i].data["visible"].toBool(true))d->context->AddOrRemoveSelected(d->objects[i],false);if(ids.contains("world")&&d->worldVisible&&!d->world.IsNull())d->context->AddOrRemoveSelected(d->world,false);for(auto& mesh:d->csg)if(ids.contains(mesh.id)&&mesh.visible)d->context->AddOrRemoveSelected(mesh.object,false);d->context->HilightSelected(false);if(redraw)d->context->UpdateCurrentViewer();}
QVector<TopoDS_Shape> NativeViewport::selectedShapes()const{if(d->boxPreview)return d->boxBaseShapes;QVector<TopoDS_Shape> shapes;if(!d->initialized)return shapes;for(d->context->InitSelected();d->context->MoreSelected();d->context->NextSelected())if(!d->sourceIndices.contains(d->context->SelectedInteractive().get())&&d->context->HasSelectedShape())shapes<<d->context->SelectedShape();return shapes;}
QJsonObject NativeViewport::selectionInfo()const{if(d->boxPreview)return d->boxBaseInfo;QJsonObject info{{"mode",d->mode},{"objects",QJsonArray::fromStringList(d->ids)}};QJsonArray elements;if(d->initialized){QMap<int,QJsonObject> entries;for(d->context->InitSelected();d->context->MoreSelected();d->context->NextSelected()){if(!d->context->HasSelectedShape())continue;auto selected=d->context->SelectedShape();for(int i=0;i<d->objects.size();++i)if(d->context->SelectedInteractive()==d->objects[i]){auto e=entries.value(i,QJsonObject{{"id",d->scene[i].data["id"]}});auto type=selected.ShapeType();if(type==TopAbs_FACE||type==TopAbs_EDGE){TopTools_IndexedMapOfShape map;TopExp::MapShapes(d->scene[i].shape,type,map);auto key=type==TopAbs_FACE?QString("faces"):QString("edges");auto a=e[key].toArray();int index=map.FindIndex(selected);if(index>0)a.append(index);e[key]=a;}entries[i]=e;}}for(auto e:entries)elements.append(e);}info["elements"]=elements;
 QJsonArray sources;if(d->initialized)for(const auto& owner:currentOwners(d->context)){
  int i=d->sourceIndices.value(owner->Selectable().get(),-1);if(i>=0)sources.append(i);
 }
 info["sourceIndices"]=sources;auto shapes=selectedShapes();if(!shapes.isEmpty()){auto s=shapes[0];info["topology"]=int(s.ShapeType());if(s.ShapeType()==TopAbs_FACE){GProp_GProps p;BRepGProp::SurfaceProperties(s,p);info["selected_area_cm2"]=p.Mass()/100.;}else if(s.ShapeType()==TopAbs_EDGE){GProp_GProps p;BRepGProp::LinearProperties(s,p);info["selected_length_mm"]=p.Mass();}}return info;}
void NativeViewport::fit(){cancelRectanglePreview();if(d->initialized){Bnd_Box box;for(const auto& body:d->scene)if(body.data["visible"].toBool(true)){auto cached=CadModel::bounds(body);if(cached.size()==6)box.Update(cached[0].toDouble(),cached[1].toDouble(),cached[2].toDouble(),cached[3].toDouble(),cached[4].toDouble(),cached[5].toDouble());}for(auto& mesh:d->csg)if(mesh.visible)box.Add(mesh.bounds);if(!d->annotationBounds.IsVoid())box.Add(d->annotationBounds);if(!d->sourceBounds.IsVoid())box.Add(d->sourceBounds);if(!box.IsVoid())d->view->FitAll(box,.1,false);else d->view->SetSize(1100);d->view->ZFitAll();d->view->Redraw();updateAnchoredLabels();}}
void NativeViewport::setView(QString orientation,bool selectedOnly){cancelRectanglePreview();
 if(!d->initialized)return;Bnd_Box box;
 if(selectedOnly){
  for(const auto& owner:currentOwners(d->context)){
   const int index=d->sourceIndices.value(owner->Selectable().get(),-1);
   if(index>=0){
    const auto& shape=d->sourcePreview.graphics.at(index).shape;Bnd_Box bounds;BRepBndLib::Add(shape,bounds);
    if(shape.ShapeType()==TopAbs_VERTEX)bounds.Enlarge(5.);
    box.Add(bounds);
   }
  }
  for(auto& mesh:d->csg)if(mesh.visible&&d->ids.contains(mesh.id))box.Add(mesh.bounds);for(const auto& body:d->scene)if(d->ids.contains(body.data["id"].toString())&&body.data["visible"].toBool(true)){auto cached=CadModel::bounds(body);if(cached.size()==6)box.Update(cached[0].toDouble(),cached[1].toDouble(),cached[2].toDouble(),cached[3].toDouble(),cached[4].toDouble(),cached[5].toDouble());}if(d->ids.contains("world")&&d->worldVisible&&!d->world.IsNull())BRepBndLib::AddOptimal(d->world->Shape(),box,false,false);if(box.IsVoid()){emit message(uiText("请先选中可见的几何体或粒子源，再使用主视图。"));return;}}
 if(orientation=="iso")d->view->SetProj(V3d_XposYnegZpos);
 else if(orientation=="xy"){d->view->SetProj(0,0,1);d->view->SetUp(0,1,0);}
 else if(orientation=="yz"){d->view->SetProj(1,0,0);d->view->SetUp(0,0,1);}
 else {d->view->SetProj(0,-1,0);d->view->SetUp(0,0,1);}
 if(selectedOnly)d->view->FitAll(box,.08,false);else fit();d->view->ZFitAll();d->view->Redraw();updateAnchoredLabels();
}
QJsonObject NativeViewport::cameraState()const{
 if(!d->initialized)return {};double x,y,z;d->view->Proj(x,y,z);auto center=d->view->Camera()->Center();return {{"projection",QJsonArray{x,y,z}},{"center_mm",QJsonArray{center.X(),center.Y(),center.Z()}},{"scale",d->view->Scale()},{"grid",d->grid},{"origin",d->origin},{"worldVisible",d->worldVisible}};
}
void NativeViewport::paintEvent(QPaintEvent*){try{initialize();if(d->initialized){d->view->Redraw();updateAnchoredLabels();}}catch(const Standard_Failure& e){emit message(QString(uiText("OpenCASCADE显示错误：%1")).arg(e.GetMessageString()));}}
void NativeViewport::resizeEvent(QResizeEvent* e){cancelRectanglePreview();QWidget::resizeEvent(e);positionOverlays();if(d->initialized){
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX)
 d->view->Window()->DoResize();
#else
 auto window=Handle(Aspect_NeutralWindow)::DownCast(d->view->Window());
 window->SetSize(qRound(width()*devicePixelRatioF()),qRound(height()*devicePixelRatioF()));
#endif
 d->view->MustBeResized();}}
void NativeViewport::mousePressEvent(QMouseEvent* e){
 if(e->button()==Qt::LeftButton)for(auto button:{d->cameraButton,d->fullScreenButton})if(button->geometry().contains(e->position().toPoint())){
  d->pressedOverlay=button;e->accept();return;
 }
 cancelRectanglePreview();setFocus(Qt::MouseFocusReason);
 d->tripleClick=e->button()==Qt::LeftButton&&d->doubleTimer.isValid()&&d->doubleTimer.elapsed()<QApplication::doubleClickInterval()&&e->modifiers()==d->doubleModifiers&&(e->position().toPoint()-d->doublePoint).manhattanLength()<QApplication::startDragDistance();
 if(d->tripleClick)d->doubleTimer.invalidate();d->last=d->down=(e->position()*devicePixelRatioF()).toPoint();d->drag=false;d->doubleClicked=false;d->boxTracking=e->button()==Qt::LeftButton;d->boxSecondary=e->modifiers()&Qt::AltModifier;if(d->editing&&e->button()==Qt::LeftButton){d->boxTracking=false;d->editDragging=true;d->editDown=d->down;d->editStart=d->number->value();e->accept();return;}if(d->initialized&&(e->button()==Qt::MiddleButton))d->view->StartRotation(d->last.x(),d->last.y());}
void NativeViewport::mouseMoveEvent(QMouseEvent* e){if(d->pressedOverlay)return;if(!d->initialized)return;auto p=(e->position()*devicePixelRatioF()).toPoint();if(d->editing&&d->editDragging){auto delta=p-d->editDown;double amount=(delta.x()*d->screenAxis.x()+delta.y()*d->screenAxis.y())*d->unitsPerPixel;d->number->setValue(d->editStart+amount);e->accept();return;}if(d->boxTracking){if((p-d->down).manhattanLength()>qRound(QApplication::startDragDistance()*devicePixelRatioF()))d->drag=true;if(d->drag){beginRectanglePreview();updateRectangle(p);selectRectangle(p,e->modifiers(),true);d->last=p;e->accept();return;}}
 if(!d->boxTracking&&(p-d->down).manhattanLength()>4)d->drag=true;if(e->buttons()&Qt::MiddleButton){if(e->modifiers()&Qt::ShiftModifier){auto delta=p-d->last;d->view->Pan(delta.x(),-delta.y());}else d->view->Rotation(p.x(),p.y());}else if(!e->buttons()){d->queryActive=false;d->context->MoveTo(p.x(),p.y(),d->view,true);}d->last=p;updateAnchoredLabels();}
void NativeViewport::mouseReleaseEvent(QMouseEvent* e){
 if(d->pressedOverlay&&e->button()==Qt::LeftButton){
  auto button=d->pressedOverlay;d->pressedOverlay=nullptr;
  if(button->geometry().contains(e->position().toPoint()))button->click();
  e->accept();return;
 }
 if(d->editing){d->editDragging=false;e->accept();return;}
 if(d->doubleClicked){d->boxTracking=false;d->doubleClicked=false;return;}
 if(d->initialized&&d->boxTracking&&d->drag&&e->button()==Qt::LeftButton){d->boxTracking=false;selectRectangle((e->position()*devicePixelRatioF()).toPoint(),e->modifiers());e->accept();return;}d->boxTracking=false;
 if(!d->initialized||d->drag||e->button()==Qt::MiddleButton)return;
 auto point=(e->position()*devicePixelRatioF()).toPoint();
 if(e->button()==Qt::RightButton){
  d->context->MoveTo(point.x(),point.y(),d->view,false);
  if(d->context->HasDetected()&&!d->context->DetectedOwner()->IsSelected()){
   // A face underneath the cursor can have a different owner from its selected solid.
   const auto hit=d->context->DetectedOwner()->Selectable();
   const auto owners=currentOwners(d->context);
   const bool withinMultiple=d->ids.size()>1&&std::any_of(owners.cbegin(),owners.cend(),[&](const auto& owner){return owner->Selectable()==hit;});
   if(!withinMultiple)clickSelection(point,Qt::NoModifier,1);
  }
  emit contextRequested(e->globalPosition().toPoint());return;
 }
 clickSelection(point,e->modifiers(),d->tripleClick?3:1);
 d->tripleClick=false;
}
void NativeViewport::mouseDoubleClickEvent(QMouseEvent* e){
 if(d->editing||!d->initialized||e->button()!=Qt::LeftButton)return;
 cancelRectanglePreview();d->doubleClicked=true;d->boxTracking=false;
 d->doublePoint=e->position().toPoint();d->doubleModifiers=e->modifiers();d->doubleTimer.restart();
 clickSelection((e->position()*devicePixelRatioF()).toPoint(),e->modifiers(),2);
}
void NativeViewport::wheelEvent(QWheelEvent* e){
 if(d->boxTracking){e->accept();return;}
 if(d->initialized){
  if(e->modifiers()&Qt::ControlModifier)querySelection((e->position()*devicePixelRatioF()).toPoint(),e->angleDelta().y()>0?1:-1);
  else {d->queryActive=false;d->view->SetScale(d->view->Scale()*std::pow(1.0015,e->angleDelta().y()));d->view->Redraw();updateAnchoredLabels();}
 }
 e->accept();
}

void NativeViewport::positionOverlays(){
 d->fullScreenButton->move(width()-d->fullScreenButton->width()-4,2);
 d->cameraButton->move(4,2);
 if(d->boxStatus)d->boxStatus->move(8,d->cameraButton->geometry().bottom()+5);
 if(!d->hint)return;d->hint->adjustSize();d->hint->move(qMax(6,width()-d->hint->width()-12),qMax(0,height()-d->hint->height()-9));d->editor->resize(qMin(330,qMax(260,width()/3)),160);d->editor->move(qMax(8,width()-d->editor->width()-18),d->fullScreenButton->geometry().bottom()+8);updateAnchoredLabels();d->hint->raise();d->editor->raise();
}
void NativeViewport::setGridVisible(bool value){d->grid=value;if(d->initialized){rebuildAnnotations();fit();}}
void NativeViewport::setOriginVisible(bool value){d->origin=value;if(d->initialized){rebuildAnnotations();fit();}}
void NativeViewport::rebuildAnnotations(){
 if(!d->initialized)return;for(auto item:d->anchoredLabels)delete item.first;d->anchoredLabels.clear();d->annotationBounds.SetVoid();for(auto object:d->annotations)d->context->Remove(object,false);d->annotations.clear();
 Bnd_Box box;for(const auto& body:d->scene)if(body.data["visible"].toBool(true)){auto cached=CadModel::bounds(body);if(cached.size()==6)box.Update(cached[0].toDouble(),cached[1].toDouble(),cached[2].toDouble(),cached[3].toDouble(),cached[4].toDouble(),cached[5].toDouble());}double lo[3]{-50,-50,-50},hi[3]{50,50,50};if(!box.IsVoid())box.Get(lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]);double span=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2],10.});
 auto display=[&](Handle(AIS_InteractiveObject) object){object->SetInfiniteState(true);d->context->Display(object,0,-1,false);d->context->Deactivate(object);d->annotations.append(object);};
 auto text=[&](QString value,gp_Pnt point,Quantity_Color color){auto label=new QLabel(value,this);label->setAttribute(Qt::WA_TransparentForMouseEvents);QColor qcolor=QColor::fromRgbF(color.Red(),color.Green(),color.Blue());label->setAutoFillBackground(true);QFont font("Arial",9);label->setFont(font);auto palette=label->palette();palette.setColor(QPalette::WindowText,qcolor);label->setPalette(palette);label->adjustSize();label->show();d->anchoredLabels.append({label,point});};
 if(d->origin){double length=qBound(10.,span*.18,100.);for(int axis=0;axis<3;++axis){double end[3]{0,0,0};end[axis]=length;auto color=axis==0?Quantity_NOC_RED:axis==1?Quantity_NOC_GREEN:Quantity_NOC_BLUE;BRep_Builder builder;TopoDS_Compound arrows;builder.MakeCompound(arrows);builder.Add(arrows,BRepBuilderAPI_MakeEdge(gp_Pnt(0,0,0),gp_Pnt(end[0],end[1],end[2])).Edge());for(int sign:{-1,1}){double tip[3]{end[0],end[1],end[2]};tip[axis]-=length*.14;tip[(axis+1)%3]+=sign*length*.055;builder.Add(arrows,BRepBuilderAPI_MakeEdge(gp_Pnt(end[0],end[1],end[2]),gp_Pnt(tip[0],tip[1],tip[2])).Edge());}Handle(AIS_Shape) object=new AIS_Shape(arrows);object->SetColor(color);object->SetWidth(2);display(object);text(QString("XYZ")[axis],gp_Pnt(end[0],end[1],end[2]),color);}text("O",gp_Pnt(0,0,0),Quantity_NOC_BLACK);d->annotationBounds.Update(0,0,0,length,length,length);}
 if(!d->grid){updateAnchoredLabels();return;}double raw=span/5.,base=std::pow(10.,std::floor(std::log10(raw))),ratio=raw/base,step=(ratio<=1?1:ratio<=2?2:ratio<=5?5:10)*base;for(int a=0;a<3;++a){lo[a]=std::floor((lo[a]-.04*span)/step)*step;hi[a]=std::ceil((hi[a]+.04*span)/step)*step;if(hi[a]-lo[a]<step)hi[a]=lo[a]+step;}
 d->annotationBounds.Update(lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]);
 BRep_Builder builder;TopoDS_Compound lines;builder.MakeCompound(lines);auto line=[&](gp_Pnt a,gp_Pnt b){builder.Add(lines,BRepBuilderAPI_MakeEdge(a,b).Edge());};

 for(int axis=0;axis<3;++axis){int b=(axis+1)%3,c=(axis+2)%3;for(double v=lo[axis];v<=hi[axis]+step*.01;v+=step){double a[3]{lo[0],lo[1],lo[2]},z[3]{lo[0],lo[1],lo[2]};a[axis]=z[axis]=v;z[b]=hi[b];line(gp_Pnt(a[0],a[1],a[2]),gp_Pnt(z[0],z[1],z[2]));z[b]=lo[b];z[c]=hi[c];line(gp_Pnt(a[0],a[1],a[2]),gp_Pnt(z[0],z[1],z[2]));a[b]-=step*.16;a[c]-=step*.08;text(QString::number(v,'g',6),gp_Pnt(a[0],a[1],a[2]),Quantity_Color(.25,.36,.48,Quantity_TOC_RGB));}double pos[3]{lo[0],lo[1],lo[2]};pos[axis]=hi[axis]+step*.25;text(QString("%1 (mm)").arg(QString("XYZ")[axis]),gp_Pnt(pos[0],pos[1],pos[2]),axis==0?Quantity_NOC_RED:axis==1?Quantity_NOC_GREEN:Quantity_NOC_BLUE);}
 Handle(AIS_Shape) grid=new AIS_Shape(lines);grid->SetColor(Quantity_Color(.48,.64,.77,Quantity_TOC_RGB));grid->SetWidth(1);display(grid);updateAnchoredLabels();
}
void NativeViewport::startEdit(QString tool,double value,gp_Vec axis,gp_Pnt anchor){cancelRectanglePreview();
 d->editing=true;d->editDragging=false;d->editor->show();{QSignalBlocker block(d->number);d->number->setMinimum(tool=="push_pull"?-1e6:.001);d->number->setValue(value);}d->screenAxis={0,-1};d->unitsPerPixel=1;if(d->initialized){d->unitsPerPixel=d->view->Convert(1);if(axis.Magnitude()>1e-9){int x,y,X,Y;d->view->Convert(anchor.X(),anchor.Y(),anchor.Z(),x,y);auto end=anchor.Translated(axis*100.);d->view->Convert(end.X(),end.Y(),end.Z(),X,Y);double length=std::hypot(X-x,Y-y);if(length>5){d->screenAxis=QPointF((X-x)/length,(Y-y)/length);d->unitsPerPixel=100./length;}}}setCursor(Qt::SizeAllCursor);setFocus();positionOverlays();
}
void NativeViewport::setEditFeedback(QString text,bool valid){d->feedback->setText(text);d->feedback->setStyleSheet(valid?"color:#25633a":"color:#b43a32");}
void NativeViewport::showPreview(const TopoDS_Shape& shape){
 if(!d->initialized)return;if(!d->preview.IsNull()){d->context->Remove(d->preview,false);d->preview.Nullify();}if(!shape.IsNull()){d->preview=new AIS_Shape(shape);d->preview->SetColor(Quantity_Color(1.,.65,.12,Quantity_TOC_RGB));d->preview->SetTransparency(.2);d->preview->Attributes()->SetFaceBoundaryDraw(true);d->context->Display(d->preview,AIS_Shaded,-1,false);d->context->Deactivate(d->preview);}d->view->Redraw();
}
void NativeViewport::stopEdit(){d->editing=false;d->editDragging=false;d->editor->hide();unsetCursor();showPreview(TopoDS_Shape());}
void NativeViewport::keyPressEvent(QKeyEvent* event){
 if(d->boxTracking){
  if(event->key()==Qt::Key_Escape){cancelRectanglePreview();event->accept();return;}
  if(d->boxPreview&&(event->key()==Qt::Key_Control||event->key()==Qt::Key_Shift)){
   auto modifiers=event->modifiers()|(event->key()==Qt::Key_Control?Qt::ControlModifier:Qt::ShiftModifier);
   selectRectangle(d->last,modifiers,true);event->accept();return;
  }
  event->accept();return; // Do not edit an unconfirmed selection.
 }
 if(!d->editing&&event->matches(QKeySequence::SelectAll)){selectAllSimilar();event->accept();return;}
 if(!d->editing&&event->key()==Qt::Key_Escape){clearSelection();event->accept();return;}
 if(!d->editing&&(event->key()==Qt::Key_Up||event->key()==Qt::Key_Down)){querySelection(d->last,event->key()==Qt::Key_Down?1:-1);event->accept();return;}
 if(d->editing&&event->key()==Qt::Key_Space){d->editDragging=false;d->number->setFocus();d->number->selectAll();event->accept();return;}
 if(d->editing&&(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter)){emit editAccepted();event->accept();return;}
 if(d->editing&&event->key()==Qt::Key_Escape){emit editCancelled();event->accept();return;}
 if(event->key()==Qt::Key_Delete){if(!d->ids.isEmpty())emit deleteRequested();event->accept();return;}QWidget::keyPressEvent(event);
}
void NativeViewport::keyReleaseEvent(QKeyEvent* event){
 if(d->boxPreview&&(event->key()==Qt::Key_Control||event->key()==Qt::Key_Shift)){
  auto modifiers=event->modifiers()&~Qt::KeyboardModifiers(event->key()==Qt::Key_Control?Qt::ControlModifier:Qt::ShiftModifier);
  selectRectangle(d->last,modifiers,true);event->accept();return;
 }
 QWidget::keyReleaseEvent(event);
}
bool NativeViewport::event(QEvent* event){
 if(d&&(event->type()==QEvent::WindowDeactivate||event->type()==QEvent::Hide||event->type()==QEvent::FocusOut||event->type()==QEvent::UngrabMouse))cancelRectanglePreview();
 return QWidget::event(event);
}
void NativeViewport::beginRectanglePreview(){
 if(d->boxPreview)return;
 d->boxBaseIds=d->ids;d->boxBaseShapes=selectedShapes();d->boxBaseInfo=selectionInfo();d->boxBaseOwners.clear();d->boxExtents.clear();
 for(d->context->InitSelected();d->context->MoreSelected();d->context->NextSelected())d->boxBaseOwners<<d->context->SelectedOwner();
 d->boxPreview=true;
}
void NativeViewport::cancelRectanglePreview(){
 if(!d->boxTracking&&!d->boxPreview)return;
 d->boxTracking=false;d->drag=true;
 if(d->initialized){
  if(!d->rubberBand.IsNull()){d->context->Remove(d->rubberBand,false);d->rubberBand.Nullify();}
  if(d->boxPreview){d->context->ClearSelected(false);activateSelectionMode();for(auto owner:d->boxBaseOwners)d->context->AddOrRemoveSelected(owner,false);d->ids=d->boxBaseIds;d->context->HilightSelected(false);}
  d->context->ClearDetected(false);d->view->Redraw();
 }
 d->boxPreview=false;d->boxPreviewElements=0;d->boxPreviewTypes={};d->boxPreviewIds.clear();d->boxBaseOwners.clear();d->boxBaseShapes.clear();d->boxBaseInfo={};d->boxExtents.clear();if(d->initialized){drawSecondary(d->secondaryOwners);d->view->Redraw();}if(d->boxStatus)d->boxStatus->hide();
}
QJsonObject NativeViewport::selectionPreviewInfo()const{
 int count=d->boxPreview?d->boxPreviewElements:0;
 auto result=d->boxPreviewTypes;result["active"]=d->boxPreview;result["objects"]=QJsonArray::fromStringList(d->boxPreviewIds);result["elements"]=count;return result;
}

double NativeViewport::currentEditValue(){d->number->interpretText();return d->number->value();}

int NativeViewport::displayedDirectionGroupCount()const{return d->sourceArrows.size();}
int NativeViewport::displayedSourceCount()const{return d->sourceObjects.size();}
void NativeViewport::setSourcePreview(SourcePreview preview,bool visible){
 cancelRectanglePreview();
 // Gesture anchors can outlive a source while its editor is open.
 d->clickBase.clear();d->clickTimer.invalidate();d->doubleTimer.invalidate();d->queryActive=false;
 d->anchor.Nullify();d->loopSeed.Nullify();d->secondaryAnchor.Nullify();
 for(int i=d->secondaryOwners.size()-1;i>=0;--i)if(d->sourceIndices.contains(d->secondaryOwners[i]->Selectable().get()))d->secondaryOwners.removeAt(i);
 d->sourcePreview=std::move(preview);d->sourcesVisible=visible;
 if(d->initialized){rebuildSources();d->view->ZFitAll();d->view->Redraw();}
}
void NativeViewport::rebuildSources(){
 if(!d->initialized)return;
 for(const auto& object:d->sourceObjects)d->context->Remove(object,false);
 for(const auto& arrow:d->sourceArrows)d->context->Remove(arrow,false);
 d->sourceIndices.clear();d->sourceArrows.clear();d->sourceObjects.clear();d->sourceBounds.SetVoid();
 if(!d->sourcesVisible)return;
 Bnd_Box model;
 for(const auto& body:d->scene)if(body.data["visible"].toBool(true)){
  const auto b=CadModel::bounds(body);if(b.size()==6)model.Update(b[0].toDouble(),b[1].toDouble(),b[2].toDouble(),b[3].toDouble(),b[4].toDouble(),b[5].toDouble());
 }
 for(const auto& mesh:d->csg)if(mesh.visible)model.Add(mesh.bounds);
 const double baseLength=model.IsVoid()?5.:std::max(.01,std::sqrt(model.SquareExtent())*.045);
 for(const auto& graphic:d->sourcePreview.graphics){
  Handle(AIS_InteractiveObject) object;
  const auto topology=graphic.shape.ShapeType();
  int mode=0;
  if(topology==TopAbs_VERTEX){
   const auto p=BRep_Tool::Pnt(TopoDS::Vertex(graphic.shape));
   Handle(AIS_Point) dot=new AIS_Point(new Geom_CartesianPoint(p));
   dot->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_O_PLUS,Quantity_NOC_MAGENTA1,6.0));
   object=dot;
   // Keep a useful view scale when a point is the only displayed object.
   d->sourceBounds.Add(p.Translated(gp_Vec(-5,-5,-5)));d->sourceBounds.Add(p.Translated(gp_Vec(5,5,5)));
  }else{
   Handle(AIS_Shape) shape=new AIS_Shape(graphic.shape);
   bool isLine=topology==TopAbs_EDGE||topology==TopAbs_WIRE;
   shape->SetColor(Quantity_Color(.95,.29,.09,Quantity_TOC_RGB));shape->SetWidth(2.);
   if(!isLine){
    mode=AIS_Shaded;shape->SetTransparency(topology==TopAbs_SOLID?.77:.50);
    shape->Attributes()->SetFaceBoundaryDraw(true);
    shape->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_Color(.95,.35,.05,Quantity_TOC_RGB),Aspect_TOL_SOLID,1.7));
   }
   object=shape;BRepBndLib::Add(graphic.shape,d->sourceBounds);
  }
  object->SetZLayer(Graphic3d_ZLayerId_Topmost);
  d->context->Display(object,mode,0,false);
  auto owner=object->GlobalSelOwner();if(!owner.IsNull())owner->SetPriority(8);
  d->sourceIndices.insert(object.get(),d->sourceObjects.size());d->sourceObjects.append(object);
  if(graphic.directions.isEmpty())continue;
  Bnd_Box box;BRepBndLib::Add(graphic.shape,box);
  const auto lo=box.CornerMin().XYZ(),hi=box.CornerMax().XYZ();
  gp_Pnt center((lo+hi)*.5);const auto half=(hi-lo)*.5;
  const double length=std::max(baseLength,half.Modulus()*.40);
  BRep_Builder builder;TopoDS_Compound arrows;builder.MakeCompound(arrows);
  for(auto ray:graphic.directions){
   double extent=std::numeric_limits<double>::infinity();
   for(int i=1;i<=3;++i)if(std::abs(ray.Coord(i))>1e-9)extent=std::min(extent,half.Coord(i)/std::abs(ray.Coord(i)));
   gp_Vec direction(ray);auto start=center.Translated(direction*extent);
   builder.Add(arrows,BRepPrimAPI_MakeCylinder(gp_Ax2(start,ray),length*.038,length*.70).Shape());
   auto neck=start.Translated(direction*(length*.70));
   builder.Add(arrows,BRepPrimAPI_MakeCone(gp_Ax2(neck,ray),length*.13,0,length*.30).Shape());
  }
  Handle(AIS_Shape) symbol=new AIS_Shape(arrows);
  symbol->SetColor(Quantity_Color(.90,.22,.035,Quantity_TOC_RGB));symbol->SetZLayer(Graphic3d_ZLayerId_Topmost);
  d->context->Display(symbol,AIS_Shaded,0,false);
  if(!owner.IsNull())symbol->SetAssemblyOwner(owner,0);
  d->sourceArrows<<symbol;BRepBndLib::Add(arrows,d->sourceBounds);
 }
}
void NativeViewport::setDiagnosticPoint(const QJsonArray& xyzCm){
 if(!d->initialized)return;
 if(!d->diagnosticPoint.IsNull()){
  d->context->Remove(d->diagnosticPoint,false);
  d->diagnosticPoint.Nullify();
 }
 if(xyzCm.size()==3){
  for(const auto& v:xyzCm)if(!v.isDouble()||!std::isfinite(v.toDouble()))return;
  gp_Pnt point(10*xyzCm[0].toDouble(),10*xyzCm[1].toDouble(),10*xyzCm[2].toDouble());
  d->diagnosticPoint=new AIS_Point(new Geom_CartesianPoint(point));
  d->diagnosticPoint->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_O_PLUS,Quantity_NOC_MAGENTA1,4.0));
  d->diagnosticPoint->SetZLayer(Graphic3d_ZLayerId_Topmost);
  d->context->Display(d->diagnosticPoint,0,-1,false);
  auto camera=d->view->Camera();
  gp_Vec move(camera->Center(),point);
  camera->SetEyeAndCenter(camera->Eye().Translated(move),point);
  d->view->ZFitAll();
 }
 d->view->Redraw();
 updateAnchoredLabels();
}
QPoint NativeViewport::projectPoint(const gp_Pnt& point)const{if(!d->initialized)return {};int x,y;d->view->Convert(point.X(),point.Y(),point.Z(),x,y);return QPoint(qRound(x/devicePixelRatioF()),qRound(y/devicePixelRatioF()));}
void NativeViewport::updateAnchoredLabels(){
 if(!d->initialized)return;
 // Native OCCT paints outside Qt's backing store. Reproduce its gradient under
 // child text so the labels have no opaque black or panel-shaped background.
 auto background=[&](QLabel* label){auto color=[&](double y){double t=qBound(0.,y/qMax(1,height()),1.);auto srgb=[](double v){return v<=.0031308?v*12.92:1.055*std::pow(v,1/2.4)-.055;};return QColor::fromRgbF(srgb(.92*(1-t)+.72*t),srgb(.95*(1-t)+.80*t),srgb(.98*(1-t)+.88*t));};QLinearGradient gradient(0,0,0,qMax(1,label->height()));gradient.setColorAt(0,color(label->y()));gradient.setColorAt(1,color(label->y()+label->height()));auto palette=label->palette();palette.setBrush(QPalette::Window,QBrush(gradient));label->setPalette(palette);};
 for(auto item:d->anchoredLabels){auto point=projectPoint(item.second);item.first->move(point+QPoint(3,2));background(item.first);item.first->setVisible(rect().adjusted(0,0,-item.first->width(),-item.first->height()).contains(point));item.first->raise();}if(d->hint){background(d->hint);d->hint->raise();}if(d->editor)d->editor->raise();d->fullScreenButton->raise();d->cameraButton->raise();
}

void NativeViewport::collectSelectedIds(){
 d->ids.clear();for(d->context->InitSelected();d->context->MoreSelected();d->context->NextSelected()){auto object=d->context->SelectedInteractive();for(auto& mesh:d->csg)if(object==mesh.object&&!d->ids.contains(mesh.id))d->ids<<mesh.id;if(object==d->world&&d->worldVisible&&!d->ids.contains("world"))d->ids<<"world";for(int i=0;i<d->objects.size();++i)if(object==d->objects[i]&&!d->ids.contains(d->scene[i].data["id"].toString()))d->ids<<d->scene[i].data["id"].toString();}
}
QRectF NativeViewport::projectedBounds(const TopoDS_Shape& shape)const{
 double loX=1e100,loY=1e100,hiX=-1e100,hiY=-1e100;bool found=false;auto include=[&](gp_Pnt p){int x,y;d->view->Convert(p.X(),p.Y(),p.Z(),x,y);loX=qMin(loX,double(x));loY=qMin(loY,double(y));hiX=qMax(hiX,double(x));hiY=qMax(hiY,double(y));found=true;};
 for(TopExp_Explorer face(shape,TopAbs_FACE);face.More();face.Next()){TopLoc_Location location;auto mesh=BRep_Tool::Triangulation(TopoDS::Face(face.Current()),location);if(mesh.IsNull())continue;for(int n=1;n<=mesh->NbNodes();++n)include(mesh->Node(n).Transformed(location.Transformation()));}
 if(!found){for(TopExp_Explorer edge(shape,TopAbs_EDGE);edge.More();edge.Next()){try{BRepAdaptor_Curve curve(TopoDS::Edge(edge.Current()));GCPnts_QuasiUniformDeflection samples(curve,qMax(1e-5,d->view->Convert(1)*.25),GeomAbs_C0);if(samples.IsDone())for(int i=1;i<=samples.NbPoints();++i)include(samples.Value(i));}catch(const Standard_Failure&){}}}
 if(!found){auto box=CadModel::bounds(shape);if(box.size()==6)for(int mask=0;mask<8;++mask)include(gp_Pnt(box[(mask&1)?3:0].toDouble(),box[(mask&2)?4:1].toDouble(),box[(mask&4)?5:2].toDouble()));}
 return found?QRectF(QPointF(loX,loY),QPointF(hiX,hiY)):QRectF();
}
void NativeViewport::updateRectangle(QPoint current){
 bool crossing=current.x()<d->down.x();auto color=crossing?Quantity_Color(.12,.72,.38,Quantity_TOC_RGB):Quantity_Color(.1,.38,.88,Quantity_TOC_RGB);if(d->rubberBand.IsNull()){d->rubberBand=new AIS_RubberBand(color,crossing?Aspect_TOL_DASH:Aspect_TOL_SOLID,color,.86,1.5);d->rubberBand->SetFilling(true);auto initial=QRect(d->down,current).normalized();int initialHeight=qRound(height()*devicePixelRatioF());d->rubberBand->SetRectangle(initial.left(),initialHeight-initial.bottom(),initial.right(),initialHeight-initial.top());d->context->Display(d->rubberBand,0,-1,false);d->context->Deactivate(d->rubberBand);}d->rubberBand->SetLineColor(color);d->rubberBand->SetFillColor(color);d->rubberBand->SetLineType(crossing?Aspect_TOL_DASH:Aspect_TOL_SOLID);auto box=QRect(d->down,current).normalized();int heightPx=qRound(height()*devicePixelRatioF());d->rubberBand->SetRectangle(box.left(),heightPx-box.bottom(),box.right(),heightPx-box.top());d->context->Redisplay(d->rubberBand,false);d->context->ClearDetected(false);
}
Owners NativeViewport::smartRectangleHits(const Owners& hits)const {
    Owners bodies,faces,edges,vertices,meshes,world;
    QHash<const AIS_InteractiveObject*,Owners> facesByBody;
    for(auto owner:hits) {
        auto object=Handle(AIS_InteractiveObject)::DownCast(owner->Selectable());
        if(d->sourceIndices.contains(object.get())){meshes<<owner;continue;}
        if(object==d->world){if(world.isEmpty())world.append(wholeShapeOwner(d->world));continue;}
        auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);
        if(brep.IsNull()||!brep->HasShape()){meshes.append(owner);continue;}
        switch(brep->Shape().ShapeType()) {
        case TopAbs_FACE:faces.append(owner);facesByBody[object.get()].append(owner);break;
        case TopAbs_EDGE:edges.append(owner);break;
        case TopAbs_VERTEX:vertices.append(owner);break;
        default:break;
        }
    }
    // A partially touched face is never promoted straight to its entire body.
    // Only a full set of hit faces can represent the complete solid. This also
    // works for crossing boxes: every face must satisfy the crossing test.
    for(auto object:d->objects) {
        auto selected=facesByBody.value(object.get());if(selected.isEmpty())continue;
        if(SelectionTopology::elements(object->Shape(),TopAbs_SOLID).isEmpty())continue;
        auto all=SelectionTopology::elements(object->Shape(),TopAbs_FACE);
        bool complete=!all.isEmpty();
        for(auto face:all){bool found=false;for(auto owner:selected){auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);if(brep->Shape().IsSame(face)){found=true;break;}}if(!found){complete=false;break;}}
        if(complete)bodies.append(object->GlobalSelOwner());
    }
    // Smart chooses the highest applicable topology in the current area.
    // CSG meshes have no BRep subfaces, and retain their cell-level selection.
    Owners result=!bodies.isEmpty()?bodies:!faces.isEmpty()?faces:!edges.isEmpty()?edges:vertices;
    result+=meshes;
    if(result.isEmpty())result=world;
    return result;
}
Owners NativeViewport::mergeSelection(Owners base,const Owners& hits,Qt::KeyboardModifiers modifiers)const {
    if(modifiers&Qt::ControlModifier)for(auto hit:hits) {
        auto face=Handle(StdSelect_BRepOwner)::DownCast(hit);
        auto object=Handle(AIS_Shape)::DownCast(hit->Selectable());
        if(face.IsNull()||object.IsNull()||face->Shape().ShapeType()!=TopAbs_FACE||object==d->world)continue;
        for(int i=base.size()-1;i>=0;--i)if(base[i]==object->GlobalSelOwner()){
            base.removeAt(i);base+=ownersForShapes(hit,SelectionTopology::elements(object->Shape(),TopAbs_FACE));
        }
    }
    auto result=mergeOwners(base,hits,modifiers);
    // Keep whole-body selection and its constituent subshapes from coexisting.
    for(auto object:d->objects)if(result.contains(object->GlobalSelOwner()))
        for(int i=result.size()-1;i>=0;--i)if(result[i]!=object->GlobalSelOwner()&&result[i]->IsSameSelectable(object))result.removeAt(i);
    return result;
}
void NativeViewport::selectRectangle(QPoint end,Qt::KeyboardModifiers modifiers,bool preview){
    bool crossing=end.x()<d->down.x(),whole=d->mode=="body";
    auto rectangle=QRect(d->down,end).normalized();
    auto previousOwners=d->boxPreview?d->boxBaseOwners:currentOwners(d->context);
    if(!preview&&!d->rubberBand.IsNull()){d->context->Remove(d->rubberBand,false);d->rubberBand.Nullify();}
    d->context->MainSelector()->AllowOverlapDetection(crossing);
    d->context->SelectRectangle(Graphic3d_Vec2i(rectangle.left(),rectangle.top()),Graphic3d_Vec2i(rectangle.right(),rectangle.bottom()),d->view,AIS_SelectionScheme_Replace);
    d->context->MainSelector()->AllowOverlapDetection(false);
    Owners hits;
    const auto window=QRectF(rectangle).adjusted(-.5,-.5,.5,.5);
    for(auto owner:currentOwners(d->context)) {
        bool contained=true;
        if(!crossing) {
            auto key=reinterpret_cast<quintptr>(owner.get());
            if(!d->boxExtents.contains(key)) {
                TopoDS_Shape shape;
                auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);
                if(!brep.IsNull())shape=brep->Shape();
                const int source=d->sourceIndices.value(owner->Selectable().get(),-1);
                if(source>=0)shape=d->sourcePreview.graphics[source].shape;
                else if(owner->IsSameSelectable(d->world))shape=d->world->Shape();
                else if(whole)for(int i=0;i<d->objects.size();++i)if(owner->IsSameSelectable(d->objects[i]))shape=d->scene[i].shape;
                if(!shape.IsNull())d->boxExtents.insert(key,projectedBounds(shape));
                else for(auto& mesh:d->csg)if(owner->IsSameSelectable(mesh.object)) {
                    auto triangulation=mesh.object->GetTriangulation();QRectF extent;bool first=true;
                    for(int i=1;i<=triangulation->NbNodes();++i){auto p=triangulation->Node(i);int x,y;d->view->Convert(p.X(),p.Y(),p.Z(),x,y);if(first){extent=QRectF(x,y,0,0);first=false;}else{extent.setLeft(qMin(extent.left(),double(x)));extent.setRight(qMax(extent.right(),double(x)));extent.setTop(qMin(extent.top(),double(y)));extent.setBottom(qMax(extent.bottom(),double(y)));}}
                    d->boxExtents.insert(key,extent);
                }
            }
            auto extent=d->boxExtents.value(key);
            contained=d->boxExtents.contains(key)&&extent.left()>=window.left()&&extent.right()<=window.right()&&extent.top()>=window.top()&&extent.bottom()<=window.bottom();
        }
        if(contained)hits.append(owner);
    }
    if(d->mode=="auto")hits=smartRectangleHits(hits);
    if(whole){Owners normalized;for(auto owner:hits){if(owner->IsSameSelectable(d->world))owner=wholeShapeOwner(d->world);if(!normalized.contains(owner))normalized.append(owner);}hits=normalized;}
    auto resultOwners=mergeSelection(d->boxSecondary?d->secondaryOwners:previousOwners,hits,modifiers);
    installOwners(resultOwners);collectSelectedIds();auto resultIds=d->ids;
    QJsonObject counts{{"bodies",0},{"faces",0},{"edges",0},{"vertices",0}};
    if(!d->boxSecondary)for(auto owner:resultOwners){
     int index=d->sourceIndices.value(owner->Selectable().get(),-1);
     if(index>=0)resultIds<<"source:"+QString::number(index);
    }
    for(auto owner:resultOwners){if(d->sourceIndices.contains(owner->Selectable().get())){counts["sources"]=counts["sources"].toInt()+1;continue;}auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);QString key="bodies";if(!brep.IsNull()&&brep->HasShape()){switch(brep->Shape().ShapeType()){case TopAbs_FACE:key="faces";break;case TopAbs_EDGE:key="edges";break;case TopAbs_VERTEX:key="vertices";break;default:break;}}counts[key]=counts[key].toInt()+1;}
    if(d->boxSecondary){if(!preview)d->secondaryOwners=resultOwners;installOwners(previousOwners);d->ids=d->boxBaseIds;drawSecondary(resultOwners);}
    d->context->ClearDetected(false);d->context->HilightSelected(false);d->view->Redraw();
    if(preview){
        d->boxPreviewIds=resultIds;d->boxPreviewElements=resultOwners.size();d->boxPreviewTypes=counts;d->ids=d->boxBaseIds;
        QString operation=(d->boxSecondary?QString(uiText("辅助选择 · ")):QString())+(modifiers&Qt::ControlModifier?uiText("切换"):modifiers&Qt::ShiftModifier?uiText("追加"):uiText("替换"));
        d->boxStatus->setText(QString(uiText("%1 · %2 · %3%4体 / %5面 / %6边 / %7点\n松手确认 · Esc取消")).arg(crossing?uiText("相交框选"):uiText("全包框选"),operation,d->mode=="auto"?uiText("智能预选 "):uiText("预选 ")).arg(counts["bodies"].toInt()).arg(counts["faces"].toInt()).arg(counts["edges"].toInt()).arg(counts["vertices"].toInt())+(counts["sources"].toInt()?QString(uiText(" · %1 个粒子源")).arg(counts["sources"].toInt()):QString()));
        d->boxStatus->adjustSize();d->boxStatus->show();d->boxStatus->raise();
    }else{
        d->boxPreview=false;d->boxPreviewElements=0;d->boxPreviewTypes={};d->boxPreviewIds.clear();d->boxBaseOwners.clear();d->boxBaseShapes.clear();d->boxBaseInfo={};d->boxExtents.clear();d->boxStatus->hide();
        if(d->boxSecondary)emit secondarySelectionChanged();else emit selectionChanged(d->ids);
        emit message(crossing?uiText("相交框选：选中触及矩形的几何元素"):uiText("全包框选：选中完全位于矩形内的几何元素"));
    }
}

QImage NativeViewport::renderedImage()const{
 return viewImage(size()*devicePixelRatioF(),false);
}
QImage NativeViewport::viewImage(QSize output,bool transparent)const{
 if(!d->initialized||output.isEmpty())return {};
 auto view=d->view;
 const auto update=view->SetImmediateUpdate(false);
 const auto gradient=view->GradientBackground();const auto background=view->BackgroundColor();
 auto& params=view->ChangeRenderingParams();
 const int samples=params.NbMsaaSamples,resolution=params.Resolution;
 auto restore=qScopeGuard([&]{
  params.NbMsaaSamples=samples;params.Resolution=resolution;
  if(transparent){view->SetBackgroundColor(background);view->SetBgGradientStyle(gradient.BgGradientFillMethod(),false);}
  view->SetImmediateUpdate(update);view->Redraw();
 });
 if(transparent){view->SetBgGradientStyle(Aspect_GradientFillMethod_None,false);view->SetBackgroundColor(Quantity_NOC_BLACK);}
 params.NbMsaaSamples=std::max(samples,4);
 params.Resolution=std::max(1,qRound(resolution*output.width()/(width()*devicePixelRatioF())));
 Image_PixMap dark,light;
 auto render=[&](Image_PixMap& pixels){return view->ToPixMap(pixels,output.width(),output.height(),Graphic3d_BT_RGB);};
 if(!render(dark)){
  // Some display contexts cannot allocate a multisampled framebuffer for off-screen export.
  params.NbMsaaSamples=0;
  if(!render(dark))return {};
 }
 // Reconstruct coverage from two linear-light mattes. The native GL alpha
 // blend factors used by transparent AIS shapes vary by display method.
 if(transparent){view->SetBackgroundColor(Quantity_NOC_WHITE);if(!render(light))return {};}
 QImage image(output,transparent?QImage::Format_RGBA8888:QImage::Format_RGB888);
 if(image.isNull())return {};
 static const auto linear=[]{
  std::array<double,256> table{};for(int i=0;i<256;++i)table[i]=Quantity_Color::Convert_sRGB_To_LinearRGB(i/255.);return table;
 }();
 for(int y=0;y<output.height();++y){
  const auto black=dark.Row(y);auto dest=image.scanLine(y);
  if(!transparent){std::memcpy(dest,black,size_t(output.width())*3);continue;}
  const auto white=light.Row(y);
  for(int x=0;x<output.width();++x){
   const auto b=black+3*x,w=white+3*x;auto pixel=dest+4*x;
   if(b[0]==w[0]&&b[1]==w[1]&&b[2]==w[2]){std::memcpy(pixel,b,3);pixel[3]=255;continue;}
   const double alpha=std::clamp(1.-((linear[w[0]]-linear[b[0]])+(linear[w[1]]-linear[b[1]])+(linear[w[2]]-linear[b[2]]))/3.,0.,1.);
   pixel[3]=qRound(255*alpha);
   for(int c=0;c<3;++c)pixel[c]=pixel[3]?qRound(255*Quantity_Color::Convert_LinearRGB_To_sRGB(std::min(1.,linear[b[c]]/alpha))):0;
  }
 }
 QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);
 painter.scale(double(output.width())/width(),double(output.height())/height());
 for(const auto& label:d->anchoredLabels)if(label.first->isVisible()){
  painter.setFont(label.first->font());painter.setPen(label.first->palette().color(QPalette::WindowText));
  painter.drawText(label.first->geometry(),Qt::AlignLeft|Qt::AlignVCenter,label.first->text());
 }
 painter.end();image.setDotsPerMeterX(11811);image.setDotsPerMeterY(11811);return image;
}
void NativeViewport::installOwners(const Owners& owners) {
    d->context->ClearSelected(false);
    for(auto owner:owners)d->context->AddOrRemoveSelected(owner,false);
    d->context->HilightSelected(false);
}
Owners NativeViewport::ownersForShapes(const Handle(SelectMgr_EntityOwner)& seed,const QVector<TopoDS_Shape>& shapes)const {
    Owners result;
    // Reuse native owners where available so subsequent clicks/box selection
    // address the same topology. Custom owners cover inactive selection modes.
    Handle(SelectMgr_IndexedMapOfOwner) available=new SelectMgr_IndexedMapOfOwner;
    auto object=Handle(AIS_InteractiveObject)::DownCast(seed->Selectable());
    d->context->EntityOwners(available,object,-1);
    for(const auto& shape:shapes) {
        Handle(SelectMgr_EntityOwner) match;
        for(int i=1;i<=available->Extent();++i) {
            auto owner=Handle(StdSelect_BRepOwner)::DownCast(available->FindKey(i));
            if(!owner.IsNull()&&owner->HasShape()&&owner->Shape().IsSame(shape)){match=owner;break;}
        }
        if(match.IsNull())match=new StdSelect_BRepOwner(shape,seed->Selectable(),5,true);
        result.append(match);
    }
    return result;
}
void NativeViewport::clickSelection(QPoint point,Qt::KeyboardModifiers modifiers,int count) {
    bool secondary=modifiers&Qt::AltModifier;
    if(!d->queryActive||(point-d->queryPoint).manhattanLength()>3)
        d->context->MoveTo(point.x(),point.y(),d->view,false);
    auto seed=d->context->DetectedOwner();
    auto base=secondary?d->secondaryOwners:currentOwners(d->context);
    // A double/triple click is one gesture. Ctrl toggles the entire expansion
    // against the selection before its first click, not the intermediate hit.
    if(count>1 && d->clickTimer.isValid() && secondary==d->clickSecondary &&
       modifiers==d->clickModifiers && (point-d->clickPoint).manhattanLength()<qRound(QApplication::startDragDistance()*devicePixelRatioF()) &&
       (count==3 || d->clickTimer.elapsed()<QApplication::doubleClickInterval()))base=d->clickBase;
    else {d->clickBase=base;d->clickPoint=point;d->clickModifiers=modifiers;d->clickSecondary=secondary;d->clickTimer.restart();}
    auto& anchor=secondary?d->secondaryAnchor:d->anchor;
    Owners hits;
    if(!seed.IsNull()) {
        hits.append(seed);
        auto brep=Handle(StdSelect_BRepOwner)::DownCast(seed);
        auto object=Handle(AIS_Shape)::DownCast(seed->Selectable());
        if(!object.IsNull()&&!brep.IsNull()&&brep->HasShape()&&object!=d->world&&!d->sourceIndices.contains(object.get())) {
            auto shape=brep->Shape();
            if(count==3)hits={object->GlobalSelOwner()};
            else if(count==2) {
                if(sameOwner(seed,d->loopSeed))++d->loopIndex;else {d->loopSeed=seed;d->loopIndex=0;}
                auto loops=SelectionTopology::loops(object->Shape(),shape);
                if(!loops.isEmpty())hits=ownersForShapes(seed,loops[d->loopIndex%loops.size()]);
            }else if(modifiers&Qt::ShiftModifier) {
                auto first=Handle(StdSelect_BRepOwner)::DownCast(anchor);
                if(!first.IsNull()&&anchor->Selectable()==seed->Selectable())
                    hits=ownersForShapes(seed,SelectionTopology::path(object->Shape(),first->Shape(),shape));
            }
            // Ctrl-clicking a face after selecting the body removes that face
            // from the body's face set, as in SpaceClaim.
            if(count==1&&(modifiers&Qt::ControlModifier)&&shape.ShapeType()==TopAbs_FACE) {
                for(int i=base.size()-1;i>=0;--i)if(base[i]==object->GlobalSelOwner()) {
                    base.removeAt(i);base+=ownersForShapes(seed,SelectionTopology::elements(object->Shape(),TopAbs_FACE));
                }
            }
        }
        if(count==1)anchor=seed;
    }
    auto result=mergeSelection(base,hits,modifiers);
    if(seed.IsNull()&&!(modifiers&(Qt::ControlModifier|Qt::ShiftModifier)))result.clear();
    if(secondary){d->secondaryOwners=result;drawSecondary(result);emit secondarySelectionChanged();}
    else {installOwners(result);collectSelectedIds();emit selectionChanged(d->ids);drawSecondary(d->secondaryOwners);}
    d->queryActive=false;d->context->ClearDetected(false);d->view->Redraw();
    int index=seed.IsNull()?-1:d->sourceIndices.value(seed->Selectable().get(),-1);
    if(index>=0&&!secondary){
     const auto graphic=d->sourcePreview.graphics.at(index);
     if(count==2){d->doubleTimer.invalidate();emit sourceActivated(graphic.sourceRow,graphic.xmlOrdinal);}
     else if(seed->IsSelected())emit sourcePicked(graphic.sourceRow,graphic.xmlOrdinal);
    }
}
void NativeViewport::querySelection(QPoint point,int direction) {
    if(!d->initialized)return;
    if(!d->queryActive||(point-d->queryPoint).manhattanLength()>3)d->context->MoveTo(point.x(),point.y(),d->view,false);
    if(direction>0)d->context->HilightNextDetected(d->view,true);
    else d->context->HilightPreviousDetected(d->view,true);
    d->queryPoint=point;d->queryActive=true;
}
void NativeViewport::drawSecondary(const Owners& owners) {
    if(!d->initialized)return;
    for(auto object:d->secondaryVisuals)d->context->Remove(object,false);
    d->secondaryVisuals.clear();
    for(auto owner:owners) {
        Handle(AIS_InteractiveObject) visual;
        auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);
        auto mesh=Handle(AIS_Triangulation)::DownCast(owner->Selectable());
        int mode=AIS_Shaded;
        if(!brep.IsNull()&&brep->HasShape())visual=new AIS_Shape(brep->Shape());
        else if(!mesh.IsNull()){visual=new AIS_Triangulation(mesh->GetTriangulation());mode=0;}
        if(visual.IsNull())continue;
        auto color=Quantity_Color(.05,.35,1.,Quantity_TOC_RGB);
        if(owner->IsSameSelectable(d->world))mode=AIS_WireFrame;
        visual->SetMaterial(Graphic3d_NOM_PLASTIC);
        visual->SetColor(color);visual->SetWidth(4.);
        visual->SetZLayer(Graphic3d_ZLayerId_Topmost);
        d->context->Display(visual,mode,-1,false);d->context->Deactivate(visual);
        d->secondaryVisuals.append(visual);
    }
}
QJsonObject NativeViewport::secondarySelectionInfo()const {
    QJsonArray objects;int faces=0,edges=0,vertices=0;
    for(auto owner:d->secondaryOwners) {
        for(int i=0;i<d->objects.size();++i)if(owner->IsSameSelectable(d->objects[i])&&!objects.contains(d->scene[i].data["id"]))objects.append(d->scene[i].data["id"]);
        for(auto& mesh:d->csg)if(owner->IsSameSelectable(mesh.object)&&!objects.contains(mesh.id))objects.append(mesh.id);
        if(!d->world.IsNull()&&owner->IsSameSelectable(d->world)&&!objects.contains("world"))objects.append("world");
        auto brep=Handle(StdSelect_BRepOwner)::DownCast(owner);
        if(!brep.IsNull()&&brep->HasShape()){faces+=brep->Shape().ShapeType()==TopAbs_FACE;edges+=brep->Shape().ShapeType()==TopAbs_EDGE;vertices+=brep->Shape().ShapeType()==TopAbs_VERTEX;}
    }
    return {{"objects",objects},{"faces",faces},{"edges",edges},{"vertices",vertices}};
}
void NativeViewport::clearSelection() {
    cancelRectanglePreview();d->secondaryOwners.clear();d->anchor.Nullify();d->secondaryAnchor.Nullify();d->loopSeed.Nullify();d->doubleTimer.invalidate();d->clickTimer.invalidate();d->clickBase.clear();d->queryActive=false;
    applySelectedIds({});drawSecondary({});if(d->initialized)d->view->Redraw();emit selectionChanged({});emit secondarySelectionChanged();
}
void NativeViewport::selectBodies() {
    cancelRectanglePreview();auto ids=d->ids;applySelectedIds(ids);emit selectionChanged(ids);
}
void NativeViewport::selectAllSimilar() {
    if(!d->initialized)return;cancelRectanglePreview();
    auto owners=currentOwners(d->context);Owners result;
    bool subshape=false;
    if(!owners.isEmpty()) {
        auto seed=owners.last();auto brep=Handle(StdSelect_BRepOwner)::DownCast(seed);
        auto object=Handle(AIS_Shape)::DownCast(seed->Selectable());
        if(!brep.IsNull()&&!object.IsNull()&&object!=d->world&&seed!=object->GlobalSelOwner()) {
            auto type=brep->Shape().ShapeType();
            if(type==TopAbs_FACE||type==TopAbs_EDGE||type==TopAbs_VERTEX){result=ownersForShapes(seed,SelectionTopology::elements(object->Shape(),type));subshape=true;}
        }
    }
    if(!owners.isEmpty()&&d->sourceIndices.contains(owners.last()->Selectable().get())){result.clear();for(const auto& source:d->sourceObjects)result<<source->GlobalSelOwner();subshape=true;}
    if(!subshape){for(int i=0;i<d->objects.size();++i)if(d->scene[i].data["visible"].toBool(true))result.append(d->objects[i]->GlobalSelOwner());for(auto& mesh:d->csg)if(mesh.visible)result.append(mesh.object->GlobalSelOwner());}
    installOwners(result);collectSelectedIds();d->view->Redraw();emit selectionChanged(d->ids);
}
void NativeViewport::selectComponent() {
    cancelRectanglePreview();QStringList ids;
    QJsonArray selectedPath;
    QString importId,parentPath;
    for(const auto& body:d->scene)if(d->ids.contains(body.data["id"].toString())){
        selectedPath=body.data["assemblyKeys"].toArray();importId=body.data["importId"].toString();
        const auto node=body.data["assemblyNode"].toString();parentPath=node.left(node.lastIndexOf('/')+1);break;
    }
    if(selectedPath.isEmpty()){selectBodies();return;}
    for(const auto& body:d->scene){
        if(!body.data["visible"].toBool(true)||body.data["importId"].toString()!=importId)continue;
        if(!parentPath.isEmpty()){
            if(body.data["assemblyNode"].toString().startsWith(parentPath))ids<<body.data["id"].toString();
            continue;
        }
        if(!body.data["assemblyNode"].toString().isEmpty())continue;
        const auto path=body.data["assemblyKeys"].toArray();
        if(path.size()>=selectedPath.size()&&std::equal(selectedPath.begin(),selectedPath.end(),path.begin()))ids<<body.data["id"].toString();
    }
    applySelectedIds(ids);emit selectionChanged(ids);
}
