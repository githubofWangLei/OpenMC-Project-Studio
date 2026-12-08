#include "StudioLanguage.h"
#include "MeshExplorer.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr double pi=3.14159265358979323846;
QString fmt(double x){return QString::number(x,'g',6);}
QColor paletteColor(double t){
    static const QColor colors[]={"#440154","#3b528b","#21918c","#5ec962","#fde725"};
    t=std::clamp(t,0.,1.)*4;
    int i=qMin(3,int(t));double f=t-i;
    return QColor::fromRgbF(colors[i].redF()*(1-f)+colors[i+1].redF()*f,
                            colors[i].greenF()*(1-f)+colors[i+1].greenF()*f,
                            colors[i].blueF()*(1-f)+colors[i+1].blueF()*f);
}
std::array<int,2> inPlane(int normal){return {normal==0?1:0,normal==2?1:2};}
const QString axes="XYZ";
QRectF fitted(QRectF box,double width,double height){
    const double s=qMin(box.width()/width,box.height()/height);
    QRectF r(0,0,width*s,height*s);r.moveCenter(box.center());return r;
}
}

MeshCanvas::MeshCanvas(QWidget* parent):QWidget(parent){
    setObjectName("meshCanvas");setMinimumSize(350,200);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    setToolTip(uiText("左键拖动旋转三维网格，滚轮缩放，双击适应窗口。"));
}
std::array<int,3> MeshCanvas::coords(qsizetype i)const{
    return {int(i%dims[0]),int(i/dims[0]%dims[1]),int(i/dims[0]/dims[1])};
}
qsizetype MeshCanvas::index(const std::array<int,3>& c)const{
    return c[0]+qsizetype(dims[0])*(c[1]+qsizetype(dims[1])*c[2]);
}
void MeshCanvas::fit(){yaw=-2.15;pitch=.46;zoom=1;update();}
void MeshCanvas::rebuild(){
    kept=0;faces.clear();sections.clear();
    minimum=positive=std::numeric_limits<double>::infinity();maximum=-minimum;
    for(int a=0;a<3;++a)dims[a]=int(edges[a].size())-1;
    if(values.isEmpty() || *std::min_element(dims.begin(),dims.end())<=0 ||
       qsizetype(dims[0])*dims[1]*dims[2]!=values.size()){update();return;}
    firstCell=dims;lastCell={};
    auto other=inPlane(normal);
    const int crossAxis=other[0]==lineAxis?other[1]:other[0];
    QBitArray mask(values.size());
    const double az=bearing*pi/180,el=inclination*pi/180;
    const QVector3D n(std::cos(el)*std::cos(az),std::cos(el)*std::sin(az),std::sin(el));
    const auto u=QVector3D::crossProduct(n,std::abs(n.z())>.9?QVector3D(0,1,0):QVector3D(0,0,1)).normalized();
    const auto v=QVector3D::crossProduct(n,u);
    double reach=0;std::array<double,3> mid{};
    for(int a=0;a<3;++a){mid[a]=(edges[a].first()+edges[a].last())*.5;reach+=std::abs(n[a])*(edges[a].last()-edges[a].first())*.5;}
    planeDistance=offset*reach/100.;
    for(qsizetype i=0;i<values.size();++i){
        const double value=values[i];
        if(!std::isfinite(value)||value<lower||value>upper)continue;
        auto c=coords(i);
        if((view==Slice||view==Profile)&&c[normal]!=layer)continue;
        if(view==Profile && c[crossAxis]!=lineIndex)continue;
        if((view==LowerClip&&c[normal]>layer)||(view==UpperClip&&c[normal]<layer))continue;
        if(view==Oblique){
            std::array<double,3> lo{},hi{};double dmin=0,dmax=0;
            for(int a=0;a<3;++a){
                lo[a]=edges[a][c[a]]-mid[a];hi[a]=edges[a][c[a]+1]-mid[a];
                double p=n[a]*lo[a],q=n[a]*hi[a];dmin+=qMin(p,q);dmax+=qMax(p,q);
            }
            double tol=std::max(1e-14,reach*1.e-12);
            if(planeDistance<dmin-tol || planeDistance>dmax+tol ||
               (std::abs(planeDistance-dmin)<=tol && planeDistance>-reach+tol))continue;
            QVector<QVector3D> points;
            auto insert=[&](QVector3D p){for(auto q:points)if((p-q).lengthSquared()<=tol*tol)return;points<<p;};
            for(int a=0;a<3;++a)for(int corner=0;corner<8;++corner){
                if(corner&(1<<a))continue;
                QVector3D p;double d=0;
                for(int k=0;k<3;++k){const double coord=corner&(1<<k)?hi[k]:lo[k];p[k]=coord;d+=n[k]*coord;}
                const double end=d+n[a]*(hi[a]-lo[a]);
                if(std::abs(d-planeDistance)<=tol)insert(p);
                if(std::abs(end-planeDistance)<=tol){auto q=p;q[a]=hi[a];insert(q);}
                if((d<planeDistance-tol && end>planeDistance+tol)||(end<planeDistance-tol && d>planeDistance+tol)){
                    p[a]=lo[a]+(planeDistance-d)/n[a];insert(p);
                }
            }
            if(points.size()<3)continue;
            QVector3D center;for(auto p:points)center+=p;center/=points.size();
            auto angle=[&](QVector3D p){p-=center;return std::atan2(QVector3D::dotProduct(p,v),QVector3D::dotProduct(p,u));};
            std::sort(points.begin(),points.end(),[&](auto p,auto q){return angle(p)<angle(q);});
            sections.append({i,points});
        }
        for(int a=0;a<3;++a){firstCell[a]=qMin(firstCell[a],c[a]);lastCell[a]=qMax(lastCell[a],c[a]);}
        ++kept;mask.setBit(i);minimum=qMin(minimum,value);maximum=qMax(maximum,value);if(value>0)positive=qMin(positive,value);
    }
    if(view==Volume||view==LowerClip||view==UpperClip){
        std::array<qsizetype,3> stride{1,dims[0],qsizetype(dims[0])*dims[1]};
        for(qsizetype i=0;i<values.size();++i)if(mask.testBit(i)){
            auto c=coords(i);
            for(int a=0;a<3;++a){
                if(c[a]==0||!mask.testBit(i-stride[a]))faces.append({i,a,-1});
                if(c[a]+1==dims[a]||!mask.testBit(i+stride[a]))faces.append({i,a,1});
            }
        }
    }
    update();
}
QColor MeshCanvas::color(double value)const{
    if(logarithmic&&value<=0)return QColor("#a4a9af");
    double lo=logarithmic?std::log10(positive):minimum,hi=logarithmic?std::log10(maximum):maximum;
    double x=logarithmic?std::log10(value):value;
    return paletteColor(hi==lo?.5:(x-lo)/(hi-lo));
}
void MeshCanvas::legend(QPainter& p,QRectF r)const{
    const bool valid=!logarithmic||std::isfinite(positive);
    const double lo=logarithmic?positive:minimum;
    p.setPen(QColor("#283e4b"));p.drawText(QPointF(r.left(),r.top()-10),logarithmic?"Log₁₀":uiText("线性"));
    if(valid){
        QRectF strip(r.left(),r.top(),14,r.height());
        QLinearGradient grad(strip.bottomLeft(),strip.topLeft());
        for(int i=0;i<=4;++i)grad.setColorAt(i*.25,(maximum==lo)?paletteColor(.5):paletteColor(i*.25));
        p.fillRect(strip,grad);
        int ticks=maximum==lo?1:5;
        for(int i=0;i<ticks;++i){
            double t=ticks==1?.5:i*.25;
            double value=logarithmic?std::pow(10.,std::log10(lo)*(1-t)+std::log10(maximum)*t):lo*(1-t)+maximum*t;
            p.drawText(QPointF(r.left()+19,r.bottom()-r.height()*t+4),fmt(value));
        }
    }
    p.drawText(QRectF(r.left(),r.bottom()+7,r.width(),30),Qt::TextWordWrap,unit);
    if(logarithmic && minimum<=0)p.drawText(QRectF(r.left(),r.bottom()+39,r.width(),33),Qt::TextWordWrap,uiText("灰色 ≤ 0"));
}
void MeshCanvas::drawPlane(QPainter& p,QRectF box)const{
    auto ab=inPlane(normal);int a=ab[0],b=ab[1];
    const auto& xs=edges[a];const auto& ys=edges[b];auto frame=fitted(box,xs.last()-xs.first(),ys.last()-ys.first());
    auto x=[&](double v){return frame.left()+(v-xs.first())/(xs.last()-xs.first())*frame.width();};
    auto y=[&](double v){return frame.bottom()-(v-ys.first())/(ys.last()-ys.first())*frame.height();};
    std::array<int,3> c{};c[normal]=layer;
    for(c[b]=0;c[b]<dims[b];++c[b])for(c[a]=0;c[a]<dims[a];++c[a]){
        auto value=values[index(c)];if(value<lower||value>upper)continue;
        p.fillRect(QRectF(QPointF(x(xs[c[a]]),y(ys[c[b]+1])),QPointF(x(xs[c[a]+1]),y(ys[c[b]]))),color(value));
    }
    p.setPen(QColor("#44596a"));p.drawRect(frame);p.drawText(QPointF(frame.left(),frame.bottom()+18),axes[a]+QString("  %1 – %2 cm").arg(fmt(xs.first()),fmt(xs.last())));
    p.drawText(QPointF(frame.left(),frame.top()-6),axes[b]+QString("  %1 – %2 cm").arg(fmt(ys.first()),fmt(ys.last())));
}
void MeshCanvas::drawProfile(QPainter& p,QRectF box)const{
    auto ab=inPlane(normal);int cross=ab[0]==lineAxis?ab[1]:ab[0];
    std::array<int,3> c{};c[normal]=layer;c[cross]=lineIndex;
    const auto& xs=edges[lineAxis];p.setPen(QColor("#9eacb6"));p.drawRect(box);
    for(int i=0;i<=4;++i){
        double t=i*.25, y=box.bottom()-t*box.height();
        double val=logarithmic&&positive>0&&std::isfinite(positive)?
            std::pow(10.,std::log10(positive)*(1-t)+std::log10(maximum)*t):minimum*(1-t)+maximum*t;
        if(maximum==minimum && i!=2)continue;
        p.setPen(QPen(QColor("#d9dfe4"),.7));p.drawLine(QPointF(box.left(),y),QPointF(box.right(),y));
        p.setPen(QColor("#475762"));p.drawText(QRectF(box.left()-71,y-9,66,18),Qt::AlignRight|Qt::AlignVCenter,fmt(val));
    }
    QPointF previous;bool connected=false;
    for(c[lineAxis]=0;c[lineAxis]<dims[lineAxis];++c[lineAxis]){
        double v=values[index(c)];if(v<lower||v>upper||(logarithmic&&v<=0)){connected=false;continue;}
        double x=.5*(xs[c[lineAxis]]+xs[c[lineAxis]+1]);
        double low=logarithmic?std::log10(positive):minimum,high=logarithmic?std::log10(maximum):maximum;
        double t=high==low?.5:((logarithmic?std::log10(v):v)-low)/(high-low);
        QPointF pt(box.left()+(x-xs.first())/(xs.last()-xs.first())*box.width(),box.bottom()-t*box.height());
        p.setPen(QPen(QColor("#276589"),1.5));if(connected)p.drawLine(previous,pt);
        p.setBrush(color(v));p.drawEllipse(pt,2.5,2.5);previous=pt;connected=true;
    }
    p.setBrush(Qt::NoBrush);p.setPen(QColor("#334b59"));
    p.drawText(QPointF(box.left(),box.bottom()+20),axes[lineAxis]+QString("  %1 – %2 cm").arg(fmt(xs.first()),fmt(xs.last())));
    p.drawText(QPointF(box.left(),box.top()-8),unit);
}
void MeshCanvas::drawVolume(QPainter& p,QRectF box)const{
    const double cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
    std::array<double,3> eye{cp*cy,cp*sy,sp},right{-sy,cy,0},up{-sp*cy,-sp*sy,cp};
    std::array<double,3> mid{},centerOffset{};
    const bool filtered=std::isfinite(lower)||std::isfinite(upper);
    double projectedWidth=0,projectedHeight=0;
    for(int a=0;a<3;++a){
        double lo=filtered?edges[a][firstCell[a]]:edges[a].first();
        double hi=filtered?edges[a][lastCell[a]+1]:edges[a].last();
        mid[a]=lo+(hi-lo)*.5;
        centerOffset[a]=(edges[a].first()+edges[a].last())*.5-mid[a];
        projectedWidth+=std::abs(right[a])*(hi-lo);
        projectedHeight+=std::abs(up[a])*(hi-lo);
    }
    const double scale=.87*zoom*std::min(box.width()/projectedWidth,box.height()/projectedHeight);
    std::array<QPointF,3> basis;for(int a=0;a<3;++a)basis[a]=QPointF(right[a],-up[a])*scale;
    auto project=[&](double x,double y,double z){return box.center()+x*basis[0]+y*basis[1]+z*basis[2];};
    p.save();p.setClipRect(box.adjusted(-10,-10,10,10));p.setPen(Qt::NoPen);
    if(view==Oblique){
        for(const auto& cell:sections){
            QPolygonF polygon;for(auto v:cell.points)polygon<<project(v.x()+centerOffset[0],v.y()+centerOffset[1],v.z()+centerOffset[2]);
            p.setBrush(color(values[cell.cell]));p.drawPolygon(polygon);
        }
    }else{
        struct Patch {double depth;const Face* face;};
        QVector<Patch> ordered;ordered.reserve(faces.size()/2);
        std::array<QVector<QPointF>,3> pos;
        std::array<QVector<double>,3> depth;
        for(int a=0;a<3;++a){
            for(double e:edges[a])pos[a]<<basis[a]*(e-mid[a]);
            for(int i=0;i<dims[a];++i)depth[a]<<eye[a]*((edges[a][i]+edges[a][i+1])*.5-mid[a]);
        }
        for(const auto& face:faces)if(eye[face.axis]*face.side>1e-10){
            auto c=coords(face.cell);ordered.append({depth[0][c[0]]+depth[1][c[1]]+depth[2][c[2]],&face});
        }
        std::sort(ordered.begin(),ordered.end(),[](const Patch& a,const Patch& b){return a.depth<b.depth;});
        for(auto patch:ordered){
            const auto& f=*patch.face;auto c=coords(f.cell);auto ab=inPlane(f.axis);
            int a=ab[0],b=ab[1];if(f.side>0)++c[f.axis];
            QPointF o=box.center()+pos[0][c[0]]+pos[1][c[1]]+pos[2][c[2]];
            QPointF dx=pos[a][c[a]+1]-pos[a][c[a]],dy=pos[b][c[b]+1]-pos[b][c[b]];
            QPointF quad[]={o,o+dx,o+dx+dy,o+dy};p.setBrush(color(values[f.cell]));p.drawConvexPolygon(quad,4);
        }
        if(kept==values.size()){
            p.setPen(QPen(QColor(186,197,209,170),.8));p.setBrush(Qt::NoBrush);
            for(int a=0;a<3;++a){
                auto ab=inPlane(a);int b=ab[0],c=ab[1];
                for(int sb:{-1,1})for(int sc:{-1,1}){
                    if(eye[b]*sb<=0 && eye[c]*sc<=0)continue;
                    QPointF offset=box.center()+pos[b][sb>0?dims[b]:0]+pos[c][sc>0?dims[c]:0];
                    p.drawLine(offset+pos[a].first(),offset+pos[a].last());
                }
            }
        }
    }
    p.restore();
    QPointF origin(box.left()+30,box.bottom()-15);
    for(int a=0;a<3;++a){
        p.setPen(QPen(QColor(QStringList{"#a5423b","#38805a","#406aae"}[a]),2));
        auto tip=origin+QPointF(right[a],-up[a])*29;p.drawLine(origin,tip);p.drawText(tip+QPointF(2,-1),QString(axes[a]));
    }
}
void MeshCanvas::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),QColor("#f7f9fb"));p.setPen(QColor("#324958"));
    if(!kept){p.drawText(rect(),Qt::AlignCenter,values.isEmpty()?uiText("暂无三维网格"):uiText("当前范围没有匹配单元"));return;}
    QRectF box(30,32,width()-155,height()-82);
    if(view==Profile)box.adjust(45,0,0,0);
    if(view==Slice)drawPlane(p,box);else if(view==Profile)drawProfile(p,box);else drawVolume(p,box);
    legend(p,QRectF(width()-106,37,100,std::max(44,height()-130)));
    p.setPen(QColor("#324958"));p.drawText(10,height()-8,QString(uiText("最小值 %1    最大值 %2    %3")).arg(fmt(minimum),fmt(maximum),unit));
}
void MeshCanvas::mousePressEvent(QMouseEvent* e){last=e->position();}
void MeshCanvas::mouseMoveEvent(QMouseEvent* e){
    if((e->buttons()&Qt::LeftButton)&&view!=Slice&&view!=Profile){
        auto delta=e->position()-last;yaw-=delta.x()*.012;pitch=std::clamp(pitch+delta.y()*.012,-1.55,1.55);update();
    }
    last=e->position();
}
void MeshCanvas::wheelEvent(QWheelEvent* e){if(view!=Slice&&view!=Profile){zoom=std::clamp(zoom*std::pow(1.15,e->angleDelta().y()/120.),.1,20.);update();e->accept();}}
void MeshCanvas::mouseDoubleClickEvent(QMouseEvent*){fit();}

MeshExplorer::MeshExplorer(QWidget* parent):QWidget(parent){
    auto layout=new QVBoxLayout(this);auto bar=new QHBoxLayout;layout->addLayout(bar);
    view=new QComboBox;view->setObjectName("meshViewMode");
    view->addItems({uiText("三维网格"),uiText("平面切片"),uiText("剖开 · 保留低坐标侧"),uiText("剖开 · 保留高坐标侧"),uiText("斜切面"),uiText("沿线剖面")});bar->addWidget(view);
    limit=new QCheckBox(uiText("阈值"));limit->setObjectName("meshThreshold");bar->addWidget(limit);
    auto bound=[&](const QString& hint,const char* name){
        auto edit=new QLineEdit;edit->setObjectName(name);edit->setPlaceholderText(hint);edit->setMaximumWidth(112);
        auto val=new QDoubleValidator(edit);val->setLocale(QLocale::c());edit->setValidator(val);bar->addWidget(edit);return edit;
    };
    low=bound(uiText("下限"),"meshLow");high=bound(uiText("上限"),"meshHigh");
    limit->setToolTip(uiText("按当前显示值筛选，包含端点；留空代表该侧不限。同步筛选响应表和导出。"));
    log=new QCheckBox(uiText("对数色标"));log->setObjectName("meshLog");bar->addWidget(log);
    auto reset=new QPushButton(uiText("适应视图"));bar->addWidget(reset);bar->addStretch();
    profileOptions=new QWidget;auto profile=new QHBoxLayout(profileOptions);profile->setContentsMargins(0,0,0,0);
    along=new QComboBox;lineIndex=new QSpinBox;lineIndex->setObjectName("profileIndex");
    profile->addWidget(new QLabel(uiText("剖线方向")));profile->addWidget(along);profile->addWidget(new QLabel(uiText("面内另一轴的网格序号")));profile->addWidget(lineIndex);profile->addStretch();layout->addWidget(profileOptions);
    obliqueOptions=new QWidget;auto ob=new QHBoxLayout(obliqueOptions);ob->setContentsMargins(0,0,0,0);
    auto angle=[&](QString name,double lo,double hi,double start,QString suffix){
        ob->addWidget(new QLabel(name));auto spin=new QDoubleSpinBox;spin->setRange(lo,hi);spin->setValue(start);spin->setSuffix(suffix);spin->setKeyboardTracking(false);ob->addWidget(spin);return spin;
    };
    bearing=angle(uiText("法向方位角"),-180,180,45,"°");inclination=angle(uiText("仰角"),-90,90,30,"°");offset=angle(uiText("距中心"),-100,100,0,"%");
    ob->addStretch();layout->addWidget(obliqueOptions);
    canvas=new MeshCanvas;layout->addWidget(canvas,1);count=new QLabel;layout->addWidget(count);
    connect(reset,&QPushButton::clicked,canvas,&MeshCanvas::fit);
    for(auto spin:{bearing,inclination,offset})connect(spin,&QDoubleSpinBox::valueChanged,this,&MeshExplorer::updateView);
    connect(view,&QComboBox::currentIndexChanged,this,&MeshExplorer::updateView);
    connect(along,&QComboBox::currentIndexChanged,this,&MeshExplorer::updateView);
    connect(lineIndex,&QSpinBox::valueChanged,this,&MeshExplorer::updateView);
    connect(log,&QCheckBox::toggled,this,[this]{canvas->logarithmic=log->isChecked();canvas->update();});
    auto apply=[this]{updateView();emit thresholdChanged();};
    connect(limit,&QCheckBox::toggled,this,apply);
    connect(low,&QLineEdit::editingFinished,this,apply);connect(high,&QLineEdit::editingFinished,this,apply);
    setPlane("XY",1);
}
QJsonValue MeshExplorer::threshold() const{
    if(!limit->isChecked())return QJsonValue::Null;
    return QJsonArray{low->text(),high->text()};
}
void MeshExplorer::resetThreshold(){QSignalBlocker b(limit);limit->setChecked(false);low->clear();high->clear();updateView();}
void MeshExplorer::clear(){canvas->values.clear();canvas->edges={};resetThreshold();}
void MeshExplorer::setGrid(std::array<QVector<double>,3> e,QVector<double> v,QString unit){
    canvas->values=std::move(v);canvas->edges=std::move(e);canvas->unit=unit;updateView();
}
void MeshExplorer::setPlane(QString plane,int layer){
    if(along->count() && canvas->normal==(plane=="XY"?2:plane=="XZ"?1:0) && canvas->layer==layer-1)return;
    canvas->normal=plane=="XY"?2:plane=="XZ"?1:0;canvas->layer=layer-1;
    QSignalBlocker b(along);auto prev=along->currentText();along->clear();along->addItems({plane.left(1),plane.right(1)});
    if(along->findText(prev)>=0)along->setCurrentText(prev);
    updateView();
}
void MeshExplorer::updateView(){
    canvas->view=static_cast<MeshCanvas::View>(view->currentIndex());
    profileOptions->setVisible(canvas->view==MeshCanvas::Profile);obliqueOptions->setVisible(canvas->view==MeshCanvas::Oblique);
    low->setEnabled(limit->isChecked());high->setEnabled(limit->isChecked());
    canvas->lower=limit->isChecked()&&!low->text().isEmpty()?low->text().toDouble():-std::numeric_limits<double>::infinity();
    canvas->upper=limit->isChecked()&&!high->text().isEmpty()?high->text().toDouble():std::numeric_limits<double>::infinity();
    canvas->bearing=bearing->value();canvas->inclination=inclination->value();canvas->offset=offset->value();
    canvas->lineAxis=axes.indexOf(along->currentText());auto ab=inPlane(canvas->normal);
    int cross=ab[0]==canvas->lineAxis?ab[1]:ab[0];
    QSignalBlocker block(lineIndex);lineIndex->setRange(1,qMax(1,int(canvas->edges[cross].size())-1));canvas->lineIndex=lineIndex->value()-1;
    canvas->rebuild();
    QString hint;
    if(canvas->view==MeshCanvas::Profile && !canvas->values.isEmpty()){
        const auto& e=canvas->edges[cross];hint=QString("    %1 = %2 cm").arg(axes[cross]).arg(fmt((e[canvas->lineIndex]+e[canvas->lineIndex+1])*.5));
    }
    count->setText(QString(uiText("当前视图 %1 / %2 单元")).arg(canvas->visibleCount()).arg(canvas->values.size())+hint);
}

