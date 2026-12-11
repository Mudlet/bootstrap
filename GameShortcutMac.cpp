#include "GameShortcut.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace {

// The bundle identifiers of the apps launchers make start with this, which is
// how a launcher tells an app it may replace from one of the player's own
const QString scmBundleIdPrefix = QStringLiteral("org.mudlet.installer.game.");

// The names of the app's executable and icon, inside its bundle
const QString scmExecutable = QStringLiteral("play");
const QString scmIcon = QStringLiteral("game");

/**
 * @brief The game's name as a file name: without the '/' and ':' macOS
 * doesn't allow in one, control characters, nor a leading dot that would
 * hide it
 */
QString toFileName(const QString& name) {
    static const QRegularExpression invalid(QStringLiteral(R"([/:\x00-\x1f])"));
    static const QRegularExpression leading(QStringLiteral(R"(^[. ]+)"));
    QString fileName = name;
    fileName.remove(invalid);
    fileName.remove(leading);
    return fileName.trimmed();
}

/**
 * @brief The game's app's bundle identifier, which may only have letters,
 * digits, '-' and '.'
 */
QString bundleId(const QString& fileName) {
    static const QRegularExpression invalid(QStringLiteral(R"([^A-Za-z0-9.-]+)"));
    QString id = fileName.toLower();
    id.replace(invalid, QStringLiteral("-"));
    return scmBundleIdPrefix + id;
}

/**
 * @brief text as one argument to sh, in single quotes, which leave everything
 * but a single quote as it is
 */
QString shellQuoted(QString text) {
    text.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'%1'").arg(text);
}

/**
 * @brief Whether there is anything at path, even a link to nothing
 */
bool pathExists(const QString& path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

/**
 * @brief Whether the app at path may be replaced with the game's: if it is
 * not there yet, or a launcher made it - as its bundle identifier shows -
 * rather than being one of the player's own.
 *
 * The apps launchers make have an XML Info.plist, so a plain search of it is
 * enough; any other app's, XML or binary, doesn't have the identifier.
 */
bool mayReplace(const QString& path) {
    if (!pathExists(path)) {
        return true;
    }
    if (QFileInfo(path).isSymLink()) {
        return false;
    }
    QFile plist(path + QStringLiteral("/Contents/Info.plist"));
    return plist.open(QIODevice::ReadOnly)
        && plist.readAll().contains(QStringLiteral("<string>%1").arg(scmBundleIdPrefix).toUtf8());
}

/**
 * @brief The game's icon, in the launcher's bundle, or empty if the launcher
 * was built without one
 */
QString gameIcon() {
#if defined(LAUNCHER_GAME_ICON)
    return QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/" LAUNCHER_GAME_ICON);
#else
    return {};
#endif
}

bool writeFile(const QString& path, const QByteArray& contents) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(contents) != contents.size()) {
        qWarning() << "Could not write" << path << file.errorString();
        return false;
    }
    return true;
}

QByteArray infoPlist(const QString& name, const QString& id) {
    return QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>CFBundleDevelopmentRegion</key>\n    <string>en</string>\n"
        "    <key>CFBundleDisplayName</key>\n    <string>%1</string>\n"
        "    <key>CFBundleExecutable</key>\n    <string>%2</string>\n"
        "    <key>CFBundleIconFile</key>\n    <string>%3</string>\n"
        "    <key>CFBundleIdentifier</key>\n    <string>%4</string>\n"
        "    <key>CFBundleInfoDictionaryVersion</key>\n    <string>6.0</string>\n"
        "    <key>CFBundleName</key>\n    <string>%1</string>\n"
        "    <key>CFBundlePackageType</key>\n    <string>APPL</string>\n"
        "    <key>CFBundleShortVersionString</key>\n    <string>1.0</string>\n"
        "    <key>CFBundleVersion</key>\n    <string>1</string>\n"
        // its executable is a script, which has no architecture for macOS to
        // read, so say it runs natively, lest Apple silicon ask for Rosetta
        "    <key>LSArchitecturePriority</key>\n    <array>\n        <string>arm64</string>\n        <string>x86_64</string>\n    </array>\n"
        // it only hands over to Mudlet, so it needn't show in the Dock as it does
        "    <key>LSUIElement</key>\n    <true/>\n"
        "</dict>\n"
        "</plist>\n")
        .arg(name.toHtmlEscaped(), scmExecutable, scmIcon, id)
        .toUtf8();
}

/**
 * @brief The app's executable: open Mudlet with the game's profile. If Mudlet
 * is running already, macOS brings it forward instead, without the profile.
 */
QByteArray launchScript(const QString& gameName, const QString& mudletApp) {
    return QStringLiteral(
        "#!/bin/sh\n"
        "# Opens %1 in Mudlet. Made by the game's MudletInstaller.\n"
        "exec /usr/bin/open -a %2 --args --profile %3\n")
        .arg(gameName.simplified(), shellQuoted(mudletApp), shellQuoted(gameName))
        .toUtf8();
}

} // namespace


bool createGameApp(const QString& gameName, const QString& mudletApp) {
    const QString iconPath = gameIcon();
    if (iconPath.isEmpty()) {
        qDebug() << "The launcher has no icon for the game, so not making it an app";
        return false;
    }
    QFile icon(iconPath);
    if (!icon.open(QIODevice::ReadOnly)) {
        qWarning() << "Could not read the game's icon:" << iconPath << icon.errorString();
        return false;
    }

    const QString name = toFileName(gameName);
    if (name.isEmpty()) {
        return false;
    }
    const QFileInfo mudlet(mudletApp);
    if (!mudlet.isDir()) {
        qDebug() << "Mudlet is not at" << mudletApp;
        return false;
    }

    // beside Mudlet, in the Applications folder Spotlight and Finder look in
    const QString app = mudlet.absolutePath() + QStringLiteral("/%1.app").arg(name);
    if (!mayReplace(app)) {
        qDebug() << "Leaving alone an app a launcher didn't make:" << app;
        return false;
    }
    if (pathExists(app) && !QDir(app).removeRecursively()) {
        qWarning() << "Could not remove the game's old app:" << app;
        return false;
    }

    const QString contents = app + QStringLiteral("/Contents");
    if (!QDir().mkpath(contents + QStringLiteral("/MacOS")) || !QDir().mkpath(contents + QStringLiteral("/Resources"))) {
        qWarning() << "Could not create the game's app:" << app;
        return false;
    }

    const QString executable = contents + QStringLiteral("/MacOS/") + scmExecutable;
    const bool made = writeFile(contents + QStringLiteral("/Info.plist"), infoPlist(name, bundleId(name)))
        && writeFile(contents + QStringLiteral("/Resources/%1.icns").arg(scmIcon), icon.readAll())
        && writeFile(executable, launchScript(gameName, mudlet.absoluteFilePath()))
        && QFile::setPermissions(executable,
                                 QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                 | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                 | QFileDevice::ReadOther | QFileDevice::ExeOther);
    if (!made) {
        qWarning() << "Could not make the game's app:" << app;
        QDir(app).removeRecursively();
        return false;
    }
    qDebug() << "Created game app:" << app;
    return true;
}
