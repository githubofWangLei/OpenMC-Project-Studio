#pragma once
#include <QtWidgets>

class ResultPlot : public QWidget {
public:
    QJsonArray series;
    QString unit;
    bool timeSeries = false;
    explicit ResultPlot(QWidget* parent=nullptr);
protected:
    void paintEvent(QPaintEvent*) override;
};

