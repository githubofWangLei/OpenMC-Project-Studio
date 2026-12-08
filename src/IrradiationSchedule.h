#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QTableWidgetItem>

namespace IrradiationSchedule {
inline QSet<int> doseSteps(const QJsonArray &rows, const QJsonArray &legacyIndices)
{
    QSet<int> selected;
    bool hasRowSelection = false;
    for (int i = 0; i < rows.size(); ++i) {
        const auto row = rows[i].toObject();
        hasRowSelection |= row.contains("doseAtEnd");
        if (row.value("doseAtEnd").toBool()) selected.insert(i + 1);
    }
    if (hasRowSelection || rows.isEmpty()) return selected;
    // Old projects used the final step when the index list was missing or empty.
    if (legacyIndices.isEmpty()) selected.insert(rows.size());
    else for (auto index : legacyIndices) selected.insert(index.toInt());
    return selected;
}

inline QTableWidgetItem *doseItem(bool checked)
{
    auto *item = new QTableWidgetItem;
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    return item;
}
}
