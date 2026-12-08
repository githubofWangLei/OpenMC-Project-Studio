#pragma once
#include <QString>

class QApplication;
class QMainWindow;
class QMenuBar;

// Translate application-owned UTF-8 literals. Returned pointers have process lifetime.
const char* uiText(const char* source);

namespace StudioLanguage {
void initialize(QApplication& app);
bool english();
QString catalogText(const QString& source);
QString diagnosticText(const QString& source);
void addMenu(QMainWindow& window);
void openGuide();
}
