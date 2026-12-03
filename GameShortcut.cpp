#include "GameShortcut.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <string>

namespace {

// The icon the launcher was built with, if the game has one of its own
const QString scmGameIconResource = QStringLiteral(":/resources/game.ico");

/**
 * @brief An install of Mudlet, as Mudlet's CI/deploy-mudlet-for-windows.sh
 * packs it with Squirrel
 */
struct MudletInstall {
    // the --packId, which Squirrel installs to in %LOCALAPPDATA%
    QString folder;
    // the stub Squirrel puts in that folder to start the newest Mudlet it has
    QString exe;
    // the names Squirrel gives its shortcuts: the --packTitle, and any earlier
    QStringList shortcutNames;
};

MudletInstall mudletInstall(const bool ptb) {
    if (ptb) {
        return {QStringLiteral("Mudlet_64_-PublicTestBuild"), QStringLiteral("Mudlet PTB.exe"),
                {QStringLiteral("Mudlet (Public Test Build)")}};
    }
    return {QStringLiteral("Mudlet_64_"), QStringLiteral("Mudlet.exe"),
            {QStringLiteral("Mudlet x64"), QStringLiteral("Mudlet")}};
}

std::wstring nativePath(const QString& path) {
    return QDir::toNativeSeparators(path).toStdWString();
}

/**
 * @brief The game's name as a file name: without the characters Windows
 * doesn't allow in one, nor the trailing dots and spaces it drops
 */
QString toFileName(const QString& name) {
    static const QRegularExpression invalid(QStringLiteral(R"([\\/:*?"<>|\x00-\x1f])"));
    static const QRegularExpression trailing(QStringLiteral(R"([. ]+$)"));
    QString fileName = name;
    fileName.remove(invalid);
    fileName.remove(trailing);
    return fileName.trimmed();
}

/**
 * @brief Write the game's icon where its shortcuts can keep using it after the
 * launcher is deleted, and out of Mudlet's install folder, which updates replace
 *
 * @return The icon's path, or empty if the launcher has no icon for the game
 */
QString installGameIcon(const QString& fileName) {
    QFile resource(scmGameIconResource);
    if (!resource.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray icon = resource.readAll();

    const QString dir = qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/MudletInstaller");
    if (!QDir().mkpath(dir)) {
        qWarning() << "Could not create" << dir << "for the game's icon";
        return {};
    }

    // written rather than copied: a copy of a resource is read-only, so a
    // later launcher couldn't replace it
    const QString path = dir + QStringLiteral("/%1.ico").arg(fileName);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(icon) != icon.size()) {
        qWarning() << "Could not write the game's icon to" << path << file.errorString();
        return {};
    }
    return path;
}

class ComScope {
public:
    ComScope() : mResult(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComScope() {
        if (SUCCEEDED(mResult)) {
            CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT mResult;
};

/**
 * @brief A shell link and the file it is saved as, released when it goes
 */
class LinkFile {
public:
    LinkFile() {
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&mLink)))
            && FAILED(mLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&mFile)))) {
            mFile = nullptr;
        }
    }
    ~LinkFile() {
        if (mFile) {
            mFile->Release();
        }
        if (mLink) {
            mLink->Release();
        }
    }
    LinkFile(const LinkFile&) = delete;
    LinkFile& operator=(const LinkFile&) = delete;

    bool isValid() const { return mLink && mFile; }
    IShellLinkW* link() const { return mLink; }

    bool load(const QString& path) {
        return isValid() && QFile::exists(path) && SUCCEEDED(mFile->Load(nativePath(path).c_str(), STGM_READ));
    }

    bool save(const QString& path) {
        return isValid() && SUCCEEDED(mFile->Save(nativePath(path).c_str(), FALSE));
    }

    QFileInfo target() const {
        wchar_t path[MAX_PATH] = {};
        if (!isValid() || mLink->GetPath(path, MAX_PATH, nullptr, 0) != S_OK) {
            return {};
        }
        return QFileInfo(QString::fromWCharArray(path));
    }

private:
    IShellLinkW* mLink = nullptr;
    IPersistFile* mFile = nullptr;
};

/**
 * @brief Set link up to start Mudlet as Mudlet's own shortcut does, starting
 * from that shortcut where there is one to keep what Squirrel set up, such as
 * the app ID that keeps Mudlet's windows together on the taskbar.
 *
 * The Start menu's shortcut is tried first, as players are less likely to
 * have moved or deleted it; any that doesn't start the install's stub - one
 * left by an earlier install, say - is passed over.
 */
bool startMudlet(LinkFile& link, const MudletInstall& install) {
    const QFileInfo stub(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/%1/%2").arg(install.folder, install.exe));
    if (!stub.exists()) {
        qDebug() << "Mudlet is not at" << stub.absoluteFilePath();
        return false;
    }

    const QString startMenu = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    QStringList candidates;
    for (const QString& name : install.shortcutNames) {
        candidates << startMenu + QStringLiteral("/Mudlet Makers/%1.lnk").arg(name)
                   << desktop + QStringLiteral("/%1.lnk").arg(name);
    }

    bool loaded = false;
    for (const QString& candidate : std::as_const(candidates)) {
        // tried apart from link, so link holds nothing of one passed over
        LinkFile probe;
        if (probe.load(candidate) && probe.target() == stub && link.load(candidate)) {
            qDebug() << "Basing the game's shortcuts on" << candidate;
            loaded = true;
            break;
        }
    }
    if (!loaded) {
        qDebug() << "Basing the game's shortcuts on" << stub.absoluteFilePath();
        if (FAILED(link.link()->SetPath(nativePath(stub.absoluteFilePath()).c_str()))
            || FAILED(link.link()->SetIconLocation(nativePath(stub.absoluteFilePath()).c_str(), 0))) {
            return false;
        }
    }

    // Squirrel's shortcuts start in the folder of the Mudlet version it
    // installed, which goes when Mudlet updates - and it only updates its own
    // shortcuts - so start in the stub's, which stays
    return SUCCEEDED(link.link()->SetWorkingDirectory(nativePath(stub.absolutePath()).c_str()));
}

/**
 * @brief Whether a shortcut may be replaced with the game's: if it is not
 * there yet, or starts Mudlet - as one an earlier launcher made does - rather
 * than being one of the player's own, for another client, say.
 */
bool mayReplace(const QString& path) {
    if (!QFile::exists(path)) {
        return true;
    }
    LinkFile existing;
    return existing.load(path) && existing.target().fileName().startsWith(QStringLiteral("Mudlet"), Qt::CaseInsensitive);
}

} // namespace


bool createGameShortcuts(const QString& gameName, const bool ptb) {
    const QString fileName = toFileName(gameName);
    if (fileName.isEmpty()) {
        return false;
    }

    ComScope com;

    LinkFile link;
    if (!link.isValid()) {
        qWarning() << "Could not create a shell link";
        return false;
    }
    if (!startMudlet(link, mudletInstall(ptb))) {
        return false;
    }

    // open the game's profile, whatever else Mudlet is set to open
    QString profile = gameName;
    profile.remove(QLatin1Char('"'));
    const QString arguments = QStringLiteral("--profile \"%1\"").arg(profile);
    const QString description = QStringLiteral("Play %1 in Mudlet").arg(gameName);
    if (FAILED(link.link()->SetArguments(arguments.toStdWString().c_str()))
        || FAILED(link.link()->SetDescription(description.toStdWString().c_str()))) {
        qWarning() << "Could not set up the game's shortcut";
        return false;
    }

    const QString icon = installGameIcon(fileName);
    if (!icon.isEmpty() && FAILED(link.link()->SetIconLocation(nativePath(icon).c_str(), 0))) {
        qWarning() << "Could not give the game's shortcut its icon";
    }

    int made = 0;
    const QStringList folders{
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation),
    };
    for (const QString& folder : folders) {
        if (folder.isEmpty()) {
            continue;
        }
        const QString path = folder + QStringLiteral("/%1.lnk").arg(fileName);
        if (!mayReplace(path)) {
            qDebug() << "Leaving alone a shortcut that doesn't start Mudlet:" << path;
        } else if (link.save(path)) {
            qDebug() << "Created game shortcut:" << path;
            ++made;
        } else {
            qWarning() << "Could not create game shortcut:" << path;
        }
    }
    return made > 0;
}
