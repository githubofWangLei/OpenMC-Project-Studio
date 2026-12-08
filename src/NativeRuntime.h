#pragma once
#include <QtCore>

inline void configureStudioFontConfig() {
#ifdef Q_OS_LINUX
    // Use the distribution's installed fonts instead of the SDK's build prefix.
    if (qEnvironmentVariableIsEmpty("FONTCONFIG_FILE") && qEnvironmentVariableIsEmpty("FONTCONFIG_PATH")
            && QFileInfo::exists("/etc/fonts/fonts.conf")) {
        qputenv("FONTCONFIG_FILE", "/etc/fonts/fonts.conf");
        qputenv("FONTCONFIG_PATH", "/etc/fonts");
    }
#endif
}

inline QString studioHelper(QString name) {
#ifdef Q_OS_WIN
    name += ".exe";
#endif
    return QDir(QCoreApplication::applicationDirPath()).filePath(name);
}

inline QString studioResourcePath(const QString& name) {
#ifdef Q_OS_MACOS
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../Resources/" + name);
#else
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../" + name);
#endif
}

inline void configureStudioOcctResources() {
    QDir root(studioResourcePath("share/opencascade/resources"));
    if (!root.exists()) return;
    const QPair<const char*,const char*> resources[] = {
        {"CSF_OCCTResourcePath","."}, {"CSF_ShadersDirectory","Shaders"},
        {"CSF_MDTVTexturesDirectory","Textures"}, {"CSF_SHMessage","SHMessage"},
        {"CSF_XSMessage","XSMessage"}, {"CSF_STEPDefaults","XSTEPResource"},
        {"CSF_IGESDefaults","XSTEPResource"}, {"CSF_StandardDefaults","StdResource"},
        {"CSF_XCAFDefaults","StdResource"}, {"CSF_PluginDefaults","StdResource"}
    };
    for (auto entry : resources) {
        if (qEnvironmentVariableIsEmpty(entry.first))
            qputenv(entry.first, QFile::encodeName(root.absoluteFilePath(entry.second)));
    }
}

inline QProcessEnvironment cadConverterEnvironment(const QString& python, const QString& format) {
    auto env = QProcessEnvironment::systemEnvironment();
    const QString bin = QFileInfo(python).absolutePath();
    env.remove("PYTHONHOME");
    env.remove("PYTHONPATH");
    env.insert("PYTHONIOENCODING", "utf-8");
#ifdef Q_OS_WIN
    env.insert("PATH", bin + ";" + qEnvironmentVariable("SystemRoot") + "/System32");
    if (format != "dagmc_h5m") {
        env.insert("PYTHONHOME", bin);
        env.insert("PYTHONPATH", QDir(bin).absoluteFilePath("../lib") + ";" + QDir(bin).absoluteFilePath("../Ext"));
    }
#else
    Q_UNUSED(format);
    env.insert("PATH", bin + QDir::listSeparator() + env.value("PATH"));
#endif
    return env;
}
