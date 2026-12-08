#include "StudioLanguage.h"
#include "ResultPlot.h"
#include <algorithm>
#include <cmath>

ResultPlot::ResultPlot(QWidget* parent): QWidget(parent) { setMinimumSize(290,160); }

void ResultPlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().base());
    QRectF box(85,20,width()-115,height()-78);
    if(series.isEmpty()){
        p.drawText(rect(),Qt::AlignCenter,uiText("暂无可绘制的数据"));
        return;
    }
    QVector<QPointF> points;
    double ymin=0,ymax=0,xmin=0,xmax=0;
    for (auto v:series) {
        auto o=v.toObject();
        double y=o["value"].toDouble(),sd=o["valueStd"].toDouble();
        double x=timeSeries?o["timeSeconds"].toDouble():points.size()+1;
        points.append({x,y});
        ymin=qMin(ymin,y-sd); ymax=qMax(ymax,y+sd); xmax=qMax(xmax,x);
    }
    if (xmax==xmin) xmax=xmin+1;
    if (ymax==ymin) ymax=ymin+1;
    p.setPen(QPen(QColor("#267dab"),1.3));
    QPointF previous;
    for (int i=0;i<points.size();++i) {
        auto v=points[i];
        QPointF pt(box.left()+(v.x()-xmin)/(xmax-xmin)*box.width(),box.bottom()-(v.y()-ymin)/(ymax-ymin)*box.height());
        auto dy=series[i].toObject()["valueStd"].toDouble()/(ymax-ymin)*box.height();
        if (i) p.drawLine(previous,pt);
        p.drawEllipse(pt,2,2);
        p.drawLine(pt-QPointF(0,dy),pt+QPointF(0,dy));
        previous=pt;
    }
    p.setPen(palette().text().color());
    p.drawText(3,25,QString::number(ymax,'g',6));
    p.drawText(QPointF(3,box.bottom()),QString::number(ymin,'g',6));
    p.drawText(12,height()-9,timeSeries?QString(uiText("累计时间 0–%1 s   %2")).arg(xmax).arg(unit):uiText("本页统计 bin 顺序   误差棒 1σ   ")+unit);
    p.setPen(palette().mid().color());
    p.drawRect(box);
}

