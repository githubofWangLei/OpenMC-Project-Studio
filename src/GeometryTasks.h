#pragma once

#include <QJsonObject>
#include <QWidget>
#include <memory>

class GeometryTasks : public QWidget {
    Q_OBJECT
public:
    explicit GeometryTasks(QWidget* parent = nullptr);
    ~GeometryTasks() override;
    QJsonObject value() const;
    void setValue(const QJsonObject& options);
    void setDomains(const QJsonObject& cfg);
    void showResults(const QString& runFolder);

signals:
    void changed();
    void taskRequested(QString task);
    void volumesReady(QJsonObject volumes);

private:
    struct Ui;
    std::unique_ptr<Ui> ui;
    void updateSelectionLists();
    void updateControls();
    void transferVolumes();
    void showPlot(const QJsonObject& plot);
    void inspectPixel(QPoint pixel);
};
