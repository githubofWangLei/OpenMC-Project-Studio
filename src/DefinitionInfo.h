#pragma once
#include <QtWidgets>

class DefinitionInfo : public QSplitter {
public:
    enum class Kind { Material, Tally, Source };
    DefinitionInfo(Kind kind, QWidget* parent=nullptr);
    void display(const QJsonObject& object, const QString& emptyMessage={});
    static QString summary(Kind kind, const QJsonObject& object);
private:
    Kind kind;
    QJsonObject current;
    QString emptyText;
    QLabel* rawHeading;
    QPlainTextEdit *basic, *raw;
};

