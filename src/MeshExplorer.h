#pragma once
#include <QtWidgets>
#include <array>
#include <limits>

class MeshCanvas : public QWidget {
public:
    enum View { Volume, Slice, LowerClip, UpperClip, Oblique, Profile };
    explicit MeshCanvas(QWidget* parent=nullptr);
    std::array<QVector<double>,3> edges;
    QVector<double> values;
    QString unit;
    View view=Volume;
    int normal=2, layer=0, lineAxis=0, lineIndex=0;
    bool logarithmic=false;
    double lower=-std::numeric_limits<double>::infinity(),upper=std::numeric_limits<double>::infinity();
    double bearing=45,inclination=30,offset=0;
    void rebuild();
    void fit();
    qsizetype visibleCount() const{return kept;}
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
private:
    struct Face {qsizetype cell; int axis,side;};
    struct Section {qsizetype cell; QVector<QVector3D> points;};
    QVector<Face> faces;
    QVector<Section> sections;
    std::array<int,3> dims{},firstCell{},lastCell{};
    qsizetype kept=0;
    double minimum=0,maximum=0,positive=0,planeDistance=0;
    double yaw=-2.15,pitch=.46,zoom=1;
    QPointF last;
    std::array<int,3> coords(qsizetype i) const;
    qsizetype index(const std::array<int,3>& c) const;
    QColor color(double) const;
    void legend(QPainter&,QRectF) const;
    void drawPlane(QPainter&,QRectF) const;
    void drawProfile(QPainter&,QRectF) const;
    void drawVolume(QPainter&,QRectF) const;
};

class MeshExplorer : public QWidget {
    Q_OBJECT
public:
    explicit MeshExplorer(QWidget* parent=nullptr);
    MeshCanvas* canvas;
    void setGrid(std::array<QVector<double>,3> edges,QVector<double> values,QString unit);
    void clear();
    void resetThreshold();
    void setPlane(QString plane,int layer);
    QJsonValue threshold() const;
signals:
    void thresholdChanged();
private:
    QComboBox *view,*along;
    QCheckBox *limit,*log;
    QLineEdit *low,*high;
    QSpinBox *lineIndex;
    QDoubleSpinBox *bearing,*inclination,*offset;
    QWidget *profileOptions,*obliqueOptions;
    QLabel* count;
    void updateView();
};

