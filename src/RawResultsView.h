#pragma once
#include <QtWidgets>

class RawResultsView : public QWidget {
    Q_OBJECT
public:
    explicit RawResultsView(QWidget* parent=nullptr);
    void showPage(const QJsonObject& data);
signals:
    void requested(QString path,qint64 offset);
private:
    QString path;
    qint64 offset=0,step=1;
    QLabel *location,*pageInfo;
    QPushButton *up,*back,*next;
    QListWidget* children;
    QPlainTextEdit* preview;
};
