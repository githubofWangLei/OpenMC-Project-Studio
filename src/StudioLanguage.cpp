#include "StudioLanguage.h"
#include <QtWidgets>

static void initializeLanguageResources() { Q_INIT_RESOURCE(viewer); }

namespace {
bool useEnglish = false;
QHash<QByteArray,QByteArray> catalog;

std::unique_ptr<QSettings> preferences() {
    const QString directory = qEnvironmentVariable("OPENMC_STUDIO_SETTINGS_DIR");
    if (!directory.isEmpty())
        return std::make_unique<QSettings>(QDir(directory).filePath("language.ini"), QSettings::IniFormat);
    return std::make_unique<QSettings>("OpenMCStudio", "OpenMCStudio");
}

QString normalized(QString code) {
    code = code.trimmed().toLower().replace('-', '_').section('_', 0, 0);
    return code == "zh" ? QString("zh_CN") : code == "en" ? QString("en") : QString();
}

// Standalone deployments may omit Qt's optional language pack.
class ChineseButtons final : public QTranslator {
public:
    using QTranslator::QTranslator;
    bool isEmpty() const override { return false; }
    QString translate(const char* context, const char* source, const char*, int) const override {
        if (qstrcmp(context, "QPlatformTheme") && qstrcmp(context, "QDialogButtonBox")
            && qstrcmp(context, "QMessageBox")) return {};
        static const QHash<QByteArray,QString> labels{
            {"OK","确定"},{"Cancel","取消"},{"Close","关闭"},{"Yes","是"},{"No","否"},
            {"Save","保存"},{"Discard","放弃"},{"Apply","应用"},{"Open","打开"},
            {"Reset","重置"},{"Help","帮助"},{"Abort","中止"},{"Retry","重试"},{"Ignore","忽略"},
            {"Yes to All","全部是"},{"No to All","全部否"},{"Save All","全部保存"}
        };
        return labels.value(QByteArray(source).replace("&",""));
    }
};
}

const char* uiText(const char* source) {
    if (!useEnglish) return source;
    const auto match = catalog.constFind(source);
    return match == catalog.cend() ? source : match.value().constData();
}

namespace StudioLanguage {
void initialize(QApplication& app) {
    initializeLanguageResources();
    const auto directory = qEnvironmentVariable("OPENMC_STUDIO_SETTINGS_DIR");
    if (!directory.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,directory);
    }
    auto language = normalized(qEnvironmentVariable("OPENMC_STUDIO_LANGUAGE"));
    if (language.isEmpty()) language = normalized(preferences()->value("ui/language").toString());
    if (language.isEmpty()) language = QLocale::system().language() == QLocale::Chinese ? "zh_CN" : "en";
    useEnglish = language == "en";
    if (useEnglish) {
        QFile file(":/data/studio-en.json");
        if (!file.open(QIODevice::ReadOnly)) qFatal("Missing embedded English user interface catalog");
        const auto entries = QJsonDocument::fromJson(file.readAll()).object();
        if (entries.isEmpty()) qFatal("Invalid embedded English user interface catalog");
        catalog.reserve(entries.size());
        for (auto it=entries.begin(); it!=entries.end(); ++it)
            catalog.insert(it.key().toUtf8(), it.value().toString().toUtf8());
    } else {
        app.installTranslator(new ChineseButtons(&app));
        auto pack = new QTranslator(&app);
        if (pack->load("qtbase_zh_CN", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            app.installTranslator(pack);
    }
}

bool english() { return useEnglish; }

QString catalogText(const QString& source) {
    if (!useEnglish) return source;
    const auto match = catalog.constFind(source.toUtf8());
    return match == catalog.cend() ? source : QString::fromUtf8(match.value());
}

QString diagnosticText(const QString& source) {
    if (!useEnglish) return source;
    const QString exact = catalogText(source);
    if (exact != source) return exact;
    // Only match known worker messages at the presentation boundary. Paths,
    // raw logs, solver files and imported names retain their original text.
    struct Message { QRegularExpression pattern; const char* key; };
    static const Message messages[] = {
        {QRegularExpression("^XML 第 ([0-9]+) 行：(.*)$"), "XML 第 %1 行：%2"},
        {QRegularExpression("^检查几何并准备显示网格 ([0-9]+) / ([0-9]+)：(.*)$"), "检查几何并准备显示网格 %1 / %2：%3"},
        {QRegularExpression("^检查 ([0-9]+) / ([0-9]+)：(.*)$"), "检查 %1 / %2：%3"},
        {QRegularExpression("^D1S 第 ([0-9]+) 行的步末时刻无效或与同一步不一致。$"), "D1S 第 %1 行的步末时刻无效或与同一步不一致。"},
        {QRegularExpression("^报告只有 ([0-9]+)/([0-9]+) 行，请将同次运行的 tally-results.csv 与 results.json 放在一起，或打开 statepoint。$"),
         "报告只有 %1/%2 行，请将同次运行的 tally-results.csv 与 results.json 放在一起，或打开 statepoint。"}
    };
    for (const auto& message : messages) {
        const auto match = message.pattern.match(source);
        if (!match.hasMatch()) continue;
        QString translated = uiText(message.key);
        const auto fields = match.capturedTexts().mid(1);
        for (const auto& field : fields) translated = translated.arg(field);
        return translated;
    }
    return source;
}

void addMenu(QMainWindow& window) {
    auto menu = window.menuBar()->addMenu("语言 / Language");
    menu->setObjectName("languageMenu");
    auto group = new QActionGroup(menu);
    for (const QString code : {QString("zh_CN"), QString("en")}) {
        auto action = menu->addAction(code == "en" ? "English" : "简体中文");
        action->setObjectName("language_" + code);
        action->setCheckable(true);
        action->setData(code);
        group->addAction(action);
        action->setChecked((code == "en") == useEnglish);
    }
    QObject::connect(group,&QActionGroup::triggered,&window,[&window](QAction* action) {
        auto settings = preferences();
        settings->setValue("ui/language",action->data());
        settings->sync();
        if (settings->status() != QSettings::NoError) {
            QMessageBox::warning(&window,"语言 / Language","无法保存界面语言。\nCould not save the language preference.");
            return;
        }
        const bool override = !normalized(qEnvironmentVariable("OPENMC_STUDIO_LANGUAGE")).isEmpty();
        QMessageBox::information(&window,"语言 / Language",override
            ? "已保存。清除 OPENMC_STUDIO_LANGUAGE 并重新启动以应用。\nPreference saved. Clear OPENMC_STUDIO_LANGUAGE and restart to apply."
            : "已保存。下次启动时使用所选语言。\nPreference saved. Restart the application to use the selected language.");
    });
}

void openGuide() {
    const QString stem = QString("User-Guide.") + (useEnglish ? "en" : "zh-CN");
    const QDir bin(QCoreApplication::applicationDirPath());
    for (const QString& prefix : {"docs/manual/", "../docs/manual/", "../Resources/docs/manual/"}) {
        const QString pdf = bin.absoluteFilePath(prefix + stem + ".pdf");
        if (QFileInfo(pdf).isFile() && QDesktopServices::openUrl(QUrl::fromLocalFile(pdf))) return;
    }
    QDesktopServices::openUrl(QUrl("https://github.com/githubofWangLei/OpenMC-Project-Studio/blob/v0.23.0/docs/manual/" + stem + ".md"));
}
}
