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
 * @brief Load Mudlet's own shortcut into link, to start from what Mudlet's
 * installer set up - its target, which survives Mudlet updates, and its app ID,
 * which keeps Mudlet's windows together on the taskbar.
 *
 * Mudlet's Squirrel installer names its shortcuts after its --packTitle, "Mudlet
 * x64" ("Mudlet" before), and files the Start menu one in a folder named after
 * its --packAuthors. The Start menu's is tried first, since players are less
 * likely to have moved or deleted it.
 */
bool loadMudletShortcut(IShellLinkW* link, IPersistFile* file) {
    const QString startMenu = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    const QStringList candidates{
        startMenu + QStringLiteral("/Mudlet Makers/Mudlet x64.lnk"),
        desktop + QStringLiteral("/Mudlet x64.lnk"),
        startMenu + QStringLiteral("/Mudlet Makers/Mudlet.lnk"),
        desktop + QStringLiteral("/Mudlet.lnk"),
    };

    for (const QString& candidate : candidates) {
        if (!QFile::exists(candidate) || FAILED(file->Load(nativePath(candidate).c_str(), STGM_READ))) {
            continue;
        }
        // an old shortcut can outlive the Mudlet it started
        wchar_t targetPath[MAX_PATH] = {};
        if (link->GetPath(targetPath, MAX_PATH, nullptr, 0) != S_OK) {
            continue;
        }
        const QFileInfo target(QString::fromWCharArray(targetPath));
        if (!target.exists()) {
            continue;
        }
        // Squirrel starts its shortcuts in the folder of the Mudlet version it
        // installed, which goes when Mudlet updates - and it only updates its
        // own shortcuts - so start in the target's folder, which stays
        if (FAILED(link->SetWorkingDirectory(nativePath(target.absolutePath()).c_str()))) {
            continue;
        }
        qDebug() << "Basing the game's shortcuts on" << candidate;
        return true;
    }
    return false;
}

/**
 * @brief Without a shortcut of Mudlet's to start from, point at the stub
 * Squirrel installs to start the newest Mudlet it has.
 */
bool targetMudletStub(IShellLinkW* link) {
    const QString stub = qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Mudlet_64_/Mudlet.exe");
    if (!QFile::exists(stub)) {
        qDebug() << "Found neither a Mudlet shortcut nor" << stub;
        return false;
    }
    qDebug() << "Basing the game's shortcuts on" << stub;
    return SUCCEEDED(link->SetPath(nativePath(stub).c_str()))
        && SUCCEEDED(link->SetWorkingDirectory(nativePath(QFileInfo(stub).absolutePath()).c_str()))
        && SUCCEEDED(link->SetIconLocation(nativePath(stub).c_str(), 0));
}

} // namespace


bool createGameShortcuts(const QString& gameName) {
    const QString fileName = toFileName(gameName);
    if (fileName.isEmpty()) {
        return false;
    }

    ComScope com;

    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&link)))) {
        qWarning() << "Could not create a shell link";
        return false;
    }
    IPersistFile* file = nullptr;
    if (FAILED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file)))) {
        qWarning() << "Could not get a shell link's file";
        link->Release();
        return false;
    }

    bool ready = loadMudletShortcut(link, file) || targetMudletStub(link);

    if (ready) {
        // open the game's profile, whatever else Mudlet is set to open
        QString profile = gameName;
        profile.remove(QLatin1Char('"'));
        const QString arguments = QStringLiteral("--profile \"%1\"").arg(profile);
        const QString description = QStringLiteral("Play %1 in Mudlet").arg(gameName);
        ready = SUCCEEDED(link->SetArguments(arguments.toStdWString().c_str()))
             && SUCCEEDED(link->SetDescription(description.toStdWString().c_str()));

        const QString icon = installGameIcon(fileName);
        if (ready && !icon.isEmpty()) {
            ready = SUCCEEDED(link->SetIconLocation(nativePath(icon).c_str(), 0));
        }
    }

    int made = 0;
    if (ready) {
        // replaces a shortcut an earlier launcher made, so it picks up any changes
        const QStringList folders{
            QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
            QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation),
        };
        for (const QString& folder : folders) {
            if (folder.isEmpty()) {
                continue;
            }
            const QString path = folder + QStringLiteral("/%1.lnk").arg(fileName);
            if (SUCCEEDED(file->Save(nativePath(path).c_str(), FALSE))) {
                qDebug() << "Created game shortcut:" << path;
                ++made;
            } else {
                qWarning() << "Could not create game shortcut:" << path;
            }
        }
    }

    file->Release();
    link->Release();
    return made > 0;
}
