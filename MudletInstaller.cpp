#include "MudletInstaller.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDebug>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMap>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QMessageBox>
#include <QTimer>
#include <QVersionNumber>

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "GameShortcut.h"
#endif

/**
 * @brief Build the asset filename pattern for the current platform
 * Matches the naming convention used by Mudlet's GitHub releases
 */
QString buildAssetPattern(const QString &os) {
    if (os == "linux/x86_64") {
        return "-linux-x64.AppImage.tar";
    } else if (os == "win/x86_64" || os == "win/x86") {
        return "-windows-64-installer.exe";
    } else if (os == "mac/arm") {
        return "-arm64.dmg";
    } else if (os == "mac/x86_64") {
        return "-x86_64.dmg";
    }
    return {};
}


QString detectOS() {
    QString osKey;

#if defined(Q_OS_WIN)
    if (sizeof(void*) == 8) {
        osKey = "win/x86_64";
    } else {
        osKey = "win/x86";
    }
#elif defined(Q_OS_MAC)
    QString architecture = QSysInfo::currentCpuArchitecture();
    if (architecture.contains("arm64")) {
        osKey = "mac/arm";
    } else if (architecture.contains("x86_64")) {
        osKey = "mac/x86_64";
    }
#elif defined(Q_OS_LINUX)
    osKey = "linux/x86_64";  // Extend for other architectures as needed
#else
    osKey = "unknown";
#endif

    return osKey;
}


QString readLaunchProfileFromResource() {
    QSettings settings(":/resources/launch.ini", QSettings::IniFormat);

    QString profile = settings.value("Settings/MUDLET_PROFILES", "").toString();

    if (profile.isEmpty()) {
        qDebug() << "MUDLET_PROFILES not found in resource file.";
    }

    return profile;
}


/**
 * @brief Verify the downloaded file sha256 with the provided hash from the release
 *
 * @param filePath Path to the file of whose hash will be computed
 * @param expectedHash Expected sha256 hash
 * @return true If the expectedHash matches the sha256 hash of the file
 * @return false If the expectedHash does not match the sha256 hash of the file
 */
bool verifyFileSha256(const QString &filePath, const QString &expectedHash) {

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qDebug() << "Failed to open file:" << filePath;
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        qDebug() << "Failed to compute SHA-256 hash.";
        return false;
    }

    file.close();

    QString hexHash = hash.result().toHex();

    if (hash.result().toHex().isEmpty()) {
        qDebug() << "SHA-256 computation failed.";
        return false;
    }

    if (hexHash.compare(expectedHash, Qt::CaseInsensitive) == 0) {
        qDebug() << "SHA-256 verification succeeded.";
        return true;
    } else {
        qDebug() << "SHA-256 verification failed.";
        qDebug() << "Computed:" << hexHash;
        qDebug() << "Expected:" << expectedHash;
        return false;
    }
}


MudletInstaller::MudletInstaller(QObject *parent) :
    QObject(parent),
    currentReply(nullptr),
    m_stateMachine(nullptr),
    retryCount(0),
    bytesAlreadyDownloaded(0) {

    // Read game name from launch profile
    gameName = readLaunchProfileFromResource();
    if (gameName.isEmpty()) {
        gameName = "your game";  // fallback if no game name is found
    }

    progressWindow = new QWidget;
    progressWindow->setWindowTitle("Downloading...");
    progressWindow->resize(400, 150);

    QVBoxLayout *layout = new QVBoxLayout(progressWindow);

    statusLabel = new QLabel("Preparing to download...", progressWindow);
    layout->addWidget(statusLabel);

    progressBar = new QProgressBar(progressWindow);
    progressBar->setRange(0, 100);
    layout->addWidget(progressBar);

    progressWindow->setLayout(layout);

    initStateMachine();
}


/**
 * @brief Initialize the QStateMachine
 * 
 */
void MudletInstaller::initStateMachine() {
    m_stateMachine = new QStateMachine(this);

    // Create states
    m_downloadFeedState = new QState(m_stateMachine);
    m_checkExistingState = new QState(m_stateMachine);
    m_downloadState = new QState(m_stateMachine);
    m_retryState = new QState(m_stateMachine);
    m_verifyHashState = new QState(m_stateMachine);
    m_installState = new QState(m_stateMachine);
    m_errorState = new QState(m_stateMachine);
    m_doneState = new QFinalState(m_stateMachine);

    // Set initial state
    m_stateMachine->setInitialState(m_downloadFeedState);

    // Connect state entry actions
    connect(m_downloadFeedState, &QState::entered, this, &MudletInstaller::fetchPlatformFeed);
    connect(m_checkExistingState, &QState::entered, this, &MudletInstaller::checkExistingFile);
    connect(m_downloadState, &QState::entered, this, &MudletInstaller::startDownload);
    connect(m_retryState, &QState::entered, this, &MudletInstaller::retryDownload);
    connect(m_verifyHashState, &QState::entered, this, &MudletInstaller::verifyHash);
    connect(m_installState, &QState::entered, this, &MudletInstaller::installApplication);
    connect(m_errorState, &QState::entered, this, &MudletInstaller::handleError);
    connect(m_doneState, &QState::entered, this, &MudletInstaller::cleanup);

    // Add state transitions
    m_downloadFeedState->addTransition(this, &MudletInstaller::feedFetched, m_checkExistingState);
    m_downloadFeedState->addTransition(this, &MudletInstaller::errorOccurred, m_errorState);

    m_checkExistingState->addTransition(this, &MudletInstaller::fileExists, m_verifyHashState);
    m_checkExistingState->addTransition(this, &MudletInstaller::fileNotExists, m_downloadState);

    m_downloadState->addTransition(this, &MudletInstaller::downloadComplete, m_verifyHashState);
    m_downloadState->addTransition(this, &MudletInstaller::errorOccurred, m_retryState);

    m_retryState->addTransition(this, &MudletInstaller::fileNotExists, m_downloadState);  // retry download
    m_retryState->addTransition(this, &MudletInstaller::errorOccurred, m_errorState);     // max retries reached

    m_verifyHashState->addTransition(this, &MudletInstaller::hashValid, m_installState);
    m_verifyHashState->addTransition(this, &MudletInstaller::hashInvalid, m_errorState);

    m_installState->addTransition(this, &MudletInstaller::installComplete, m_doneState);
    m_installState->addTransition(this, &MudletInstaller::errorOccurred, m_errorState);

    m_errorState->addTransition(this, &MudletInstaller::finished, m_doneState);

    // Connect state machine finished signal
    connect(m_stateMachine, &QStateMachine::finished, this, [this]() {
        qDebug() << "State machine finished";
        progressWindow->close();
    });

    // Debug state transitions
    connect(m_downloadFeedState, &QState::entered, this, []() { qDebug() << "Entered: DownloadFeed"; });
    connect(m_downloadFeedState, &QState::exited, this, []() { qDebug() << "Exited: DownloadFeed"; });

    connect(m_checkExistingState, &QState::entered, this, []() { qDebug() << "Entered: CheckExisting"; });
    connect(m_checkExistingState, &QState::exited, this, []() { qDebug() << "Exited: CheckExisting"; });

    connect(m_downloadState, &QState::entered, this, []() { qDebug() << "Entered: Download"; });
    connect(m_downloadState, &QState::exited, this, []() { qDebug() << "Exited: Download"; });

    connect(m_retryState, &QState::entered, this, []() { qDebug() << "Entered: Retry"; });
    connect(m_retryState, &QState::exited, this, []() { qDebug() << "Exited: Retry"; });

    connect(m_verifyHashState, &QState::entered, this, []() { qDebug() << "Entered: VerifyHash"; });
    connect(m_verifyHashState, &QState::exited, this, []() { qDebug() << "Exited: VerifyHash"; });

    connect(m_installState, &QState::entered, this, []() { qDebug() << "Entered: Install"; });
    connect(m_installState, &QState::exited, this, []() { qDebug() << "Exited: Install"; });

    connect(m_errorState, &QState::entered, this, []() { qDebug() << "Entered: Error"; });
    connect(m_errorState, &QState::exited, this, []() { qDebug() << "Exited: Error"; });

    connect(m_doneState, &QState::entered, this, []() { qDebug() << "Entered: Done"; });
}


/**
 * @brief Start the state machine
 * 
 */
void MudletInstaller::start() {
    m_stateMachine->start();
}


/**
 * @brief Query GitHub Releases API for the latest Mudlet release
 */
void MudletInstaller::fetchPlatformFeed() {
    QString os = detectOS();
    assetPattern = buildAssetPattern(os);

    m_diagnosticLog.clear();
    m_diagnosticLog << QString("Platform: %1").arg(os);
    m_diagnosticLog << QString("Asset pattern: %1").arg(assetPattern.isEmpty() ? "(none — unsupported platform)" : assetPattern);

    if (assetPattern.isEmpty()) {
        qDebug() << "No asset pattern found for platform:" << os;
        m_diagnosticLog << "Error: Unsupported platform, cannot determine asset filename.";
        emit errorOccurred();
        return;
    }

    QString feedUrl = QString("https://api.github.com/repos/Mudlet/Mudlet/releases");

    QNetworkRequest request{QUrl(feedUrl)};
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "MudletInstaller");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

    currentReply = networkManager.get(request);
    connect(currentReply, &QNetworkReply::finished, this, &MudletInstaller::onFetchPlatformFeedFinished);

    // Show the progress bar window
    progressWindow->show();
}

/**
 * @brief Called upon complete receipt of the GitHub releases feed.
 * Finds the latest matching release and its platform asset, then fetches SHA256SUMS.txt.
 */
void MudletInstaller::onFetchPlatformFeedFinished() {
    if (currentReply->error() != QNetworkReply::NoError) {
        qDebug() << "Error fetching feed:" << currentReply->errorString();
        currentReply->deleteLater();
        emit errorOccurred();
        return;
    }

    QByteArray jsonData = currentReply->readAll();
    currentReply->deleteLater();

    QJsonDocument doc = QJsonDocument::fromJson(jsonData);
    if (doc.isNull() || !doc.isArray()) {
        // Check for GitHub API error (returns object with "message" field)
        if (doc.isObject() && doc.object().contains("message")) {
            qDebug() << "GitHub API error:" << doc.object().value("message").toString();
        } else {
            qDebug() << "Invalid JSON data from GitHub API.";
        }
        emit errorOccurred();
        return;
    }

    QSettings settings(":/resources/launch.ini", QSettings::IniFormat);
    QString releaseType = settings.value("Settings/RELEASE_TYPE", "").toString();
    bool wantPTB = (releaseType == "PTB");
    m_diagnosticLog << QString("Release type: %1").arg(wantPTB ? "PTB (pre-release)" : "Stable");

    QJsonArray releasesArray = doc.array();
    QString checksumsUrl;

    qDebug() << "Feed contains" << releasesArray.size() << "releases";
    qDebug() << "Looking for asset pattern:" << assetPattern << "(wantPTB:" << wantPTB << ")";

    int releaseIndex = 0;
    for (const auto &val : releasesArray) {
        QJsonObject releaseObj = val.toObject();

        QString tagName = releaseObj.value("tag_name").toString();
        bool isPrerelease = releaseObj.value("prerelease").toBool();
        bool isDraft = releaseObj.value("draft").toBool();

        qDebug() << "Release[" << releaseIndex << "]:" << tagName
                 << "prerelease:" << isPrerelease
                 << "draft:" << isDraft;

        // Filter - PTB: prerelease=true, Release: prerelease=false
        if (wantPTB != isPrerelease) {
            qDebug() << "  Skipping: prerelease mismatch (want" << wantPTB << "got" << isPrerelease << ")";
            releaseIndex++;
            continue;
        }
        // Skip drafts
        if (isDraft) {
            qDebug() << "  Skipping: draft release";
            releaseIndex++;
            continue;
        }

        QJsonArray assets = releaseObj.value("assets").toArray();
        qDebug() << "  Scanning" << assets.size() << "assets";

        // Search assets for binary and SHA256SUMS.txt
        for (const auto &assetVal : assets) {
            QJsonObject asset = assetVal.toObject();
            QString name = asset.value("name").toString();

            qDebug() << "    Asset:" << name;

            if (name == "SHA256SUMS.txt") {
                checksumsUrl = asset.value("browser_download_url").toString();
                qDebug() << "    -> Found checksums URL:" << checksumsUrl;
                continue;
            }

            if (info.url.isEmpty() && name.contains(assetPattern, Qt::CaseInsensitive)) {
                info.url = asset.value("browser_download_url").toString();
                qDebug() << "    -> Matched asset pattern! URL:" << info.url;
            }
        }

        // If we found a matching asset in this release, use it
        if (!info.url.isEmpty()) {
            qDebug() << "Found matching release:" << tagName;
            m_diagnosticLog << QString("Matched release: %1").arg(tagName);
            m_diagnosticLog << QString("Download URL: %1").arg(info.url);
            if (!checksumsUrl.isEmpty()) {
                m_diagnosticLog << QString("Checksums URL: %1").arg(checksumsUrl);
            } else {
                m_diagnosticLog << "Checksums URL: (not found in release assets)";
            }
            break;
        }

        qDebug() << "  No matching asset in this release, continuing...";

        // Reset for next release
        checksumsUrl.clear();
        releaseIndex++;
    }

    if (info.url.isEmpty()) {
        qDebug() << "No matching asset found for pattern:" << assetPattern;
        m_diagnosticLog << QString("Error: No release asset found matching pattern \"%1\".").arg(assetPattern);
        statusLabel->setText(QString("No download found for this platform (%1)").arg(assetPattern));
        emit errorOccurred();
        return;
    }

    qDebug() << "URL:" << info.url;
    QString osStr = detectOS();

    // Extract the filename from the download URL
    QRegularExpression regex(R"(/([^/]+)\.(exe|dmg|AppImage\.tar)$)");
    QRegularExpressionMatch match = regex.match(info.url);

    if (match.hasMatch()) {
        info.appName = match.captured(1);
        if (osStr.startsWith("mac") || osStr.startsWith("linux")) {
            info.appName += "." + match.captured(2);
        }
    } else {
        qDebug() << "No match found in URL:" << info.url;
        emit errorOccurred();
        return;
    }

    outputFile = info.appName;

    // Mac may have an issue downloading a file into the .app directory
    if (osStr.startsWith("mac")) {
        outputFile = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + outputFile;
    }

    qDebug() << "OutputFile:" << outputFile;

    // Fetch SHA256SUMS.txt if available
    if (!checksumsUrl.isEmpty()) {
        qDebug() << "Fetching checksums from:" << checksumsUrl;
        QNetworkRequest request{QUrl(checksumsUrl)};
        request.setRawHeader("User-Agent", "MudletInstaller");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        currentReply = networkManager.get(request);
        connect(currentReply, &QNetworkReply::finished, this, &MudletInstaller::onChecksumsFetchFinished);
    } else {
        qDebug() << "No SHA256SUMS.txt found, proceeding without hash verification";
        emit feedFetched();
    }
}


/**
 * @brief Called upon receipt of SHA256SUMS.txt from the GitHub release.
 * Parses the checksums file to find the hash matching our download asset.
 */
void MudletInstaller::onChecksumsFetchFinished() {
    if (currentReply->error() != QNetworkReply::NoError) {
        qDebug() << "Failed to fetch checksums:" << currentReply->errorString()
                 << "- proceeding without hash verification";
        currentReply->deleteLater();
        emit feedFetched();
        return;
    }

    QString checksumData = QString::fromUtf8(currentReply->readAll());
    currentReply->deleteLater();

    // Extract the filename portion from the download URL
    QString downloadFilename = QUrl(info.url).fileName();
    m_diagnosticLog << QString("Searching SHA256SUMS.txt for: %1").arg(downloadFilename);

    // Parse SHA256SUMS.txt lines in format: "hash  filename" or "hash *filename"
    QStringList lines = checksumData.split('\n', Qt::SkipEmptyParts);
    QRegularExpression separatorRx(R"([\s*]+)");
    QRegularExpression hexRx(R"(^[0-9a-fA-F]{64}$)");

    QStringList checksumFilenames;
    for (const auto &line : lines) {
        // SHA256 hex digest is 64 characters; look for separator after that
        int separatorPos = line.indexOf(separatorRx, 64);
        if (separatorPos <= 0) {
            continue;
        }

        QString hash = line.left(separatorPos).trimmed();
        if (!hexRx.match(hash).hasMatch()) {
            continue;
        }

        QString filename = line.mid(separatorPos).trimmed().remove('*');
        checksumFilenames << filename;

        if (!downloadFilename.isEmpty() && filename.contains(downloadFilename, Qt::CaseInsensitive)) {
            info.sha256 = hash;
            qDebug() << "SHA-256:" << info.sha256;
            break;
        }
    }

    if (!checksumFilenames.isEmpty()) {
        m_diagnosticLog << QString("SHA256SUMS.txt entries (%1):").arg(checksumFilenames.size());
        for (const auto &name : checksumFilenames) {
            m_diagnosticLog << QString("  %1").arg(name);
        }
    } else {
        m_diagnosticLog << "SHA256SUMS.txt: (empty or unparseable)";
    }

    if (info.sha256.isEmpty()) {
        qDebug() << "No matching checksum found for" << downloadFilename << "in checksums file";
        m_diagnosticLog << QString("Error: No checksum entry found for \"%1\" in SHA256SUMS.txt.").arg(downloadFilename);
    } else {
        m_diagnosticLog << QString("Checksum found: %1").arg(info.sha256);
    }

    emit feedFetched();
}


/**
 * @brief Check if outputFile exists and emit corresponding state signal
 * Also determines bytes already downloaded for resume functionality
 */
void MudletInstaller::checkExistingFile() {
    statusLabel->setText("Checking existing file...");
    qDebug() << "Checking if file exists:" << outputFile;

    if (QFile::exists(outputFile)) {
        QFile file(outputFile);
        bytesAlreadyDownloaded = file.size();
        qDebug() << outputFile << "exists, size:" << bytesAlreadyDownloaded << "bytes";
        
        // If we have some bytes but not a complete file, we might want to resume
        // For now, treat any existing file as complete and verify hash
        emit fileExists();
    } else {
        bytesAlreadyDownloaded = 0;
        qDebug() << outputFile << "does not exist";
        emit fileNotExists();
    }
}


/**
 * @brief Create a request and start downloading the Mudlet installer
 * Supports resuming downloads using HTTP Range requests
 */
void MudletInstaller::startDownload() {
    QNetworkRequest request{QUrl(info.url)};
    
    // If we have bytes already downloaded, request only the remaining part
    if (bytesAlreadyDownloaded > 0) {
        QString rangeHeader = QString("bytes=%1-").arg(bytesAlreadyDownloaded);
        request.setRawHeader("Range", rangeHeader.toUtf8());
        qDebug() << "Resuming download from byte:" << bytesAlreadyDownloaded;
        statusLabel->setText(QString("Resuming %1... (attempt %2/%3)")
            .arg(info.appName)
            .arg(retryCount + 1)
            .arg(MAX_RETRIES + 1));
    } else {
        statusLabel->setText(QString("Downloading Mudlet for %1...").arg(gameName));
    }
    
    currentReply = networkManager.get(request);

    connect(currentReply, &QNetworkReply::downloadProgress, this, &MudletInstaller::onDownloadProgress);
    connect(currentReply, &QNetworkReply::finished, this, &MudletInstaller::onDownloadFinished);
    connect(currentReply, &QNetworkReply::errorOccurred, this, &MudletInstaller::onDownloadError);

}

void MudletInstaller::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal) {
    if (bytesTotal > 0) {
        int progress = static_cast<int>((bytesReceived * 100) / bytesTotal);
        progressBar->setValue(progress);
        
        // Set MB progress text on the progress bar
        progressBar->setFormat(QString("%1 / %2 MB")
            .arg(bytesReceived/1048576.0, 0, 'f', 2)
            .arg(bytesTotal/1048576.0, 0, 'f', 2));
    }
    statusLabel->setText(QString("Downloading Mudlet for %1...").arg(gameName));
}


/**
 * @brief Called upon completion of the Mudlet installer download.
 * Saves the file and supports appending to existing file when resuming.
 */
void MudletInstaller::onDownloadFinished() {
    if (currentReply->error() != QNetworkReply::NoError) {
        statusLabel->setText(QString("Error downloading file: %1").arg(currentReply->errorString()));
        emit errorOccurred();
        return;
    }

    qDebug() << "Download finished: " << outputFile;

    QFile file(outputFile);
    QIODevice::OpenMode openMode = (bytesAlreadyDownloaded > 0) ? 
        (QIODevice::WriteOnly | QIODevice::Append) : QIODevice::WriteOnly;
    
    if (file.open(openMode)) {
        file.write(currentReply->readAll());
        file.close();
        qDebug() << "Downloaded to:" << outputFile;

        // Reset retry count and bytes already downloaded on successful completion
        retryCount = 0;
        bytesAlreadyDownloaded = 0;
        
        emit downloadComplete();

    } else {
        qDebug() << "Failed to save file.";
        emit errorOccurred();
    }

    currentReply->deleteLater();
}


void MudletInstaller::onDownloadError(QNetworkReply::NetworkError error) {
    // Capture error string before deleteLater to avoid use-after-free
    QString errorString = currentReply->errorString();
    qDebug() << "Download error:" << errorString << "Error code:" << error;

    // Distinguish between retryable and non-retryable errors
    bool isRetryable = true;

    switch (error) {
        case QNetworkReply::ContentNotFoundError:      // 404
        case QNetworkReply::AuthenticationRequiredError: // 401
        case QNetworkReply::ContentAccessDenied:       // 403
        case QNetworkReply::ProtocolFailure:           // Invalid response
            isRetryable = false;
            qDebug() << "Non-retryable error detected";
            break;
        case QNetworkReply::ConnectionRefusedError:
        case QNetworkReply::RemoteHostClosedError:
        case QNetworkReply::HostNotFoundError:
        case QNetworkReply::TimeoutError:
        case QNetworkReply::OperationCanceledError:
        case QNetworkReply::TemporaryNetworkFailureError:
        case QNetworkReply::NetworkSessionFailedError:
        default:
            isRetryable = true;
            qDebug() << "Retryable error detected";
            break;
    }

    currentReply->deleteLater();

    if (!isRetryable) {
        statusLabel->setText(QString("Download failed: %1").arg(errorString));
        m_diagnosticLog << QString("Error: Non-retryable download error: %1").arg(errorString);
        // Skip retry logic and go directly to error state for non-retryable errors
        retryCount = MAX_RETRIES; // This will force retryDownload to give up immediately
    } else {
        m_diagnosticLog << QString("Download error (will retry): %1").arg(errorString);
    }

    emit errorOccurred();
}


/**
 * @brief Verify the hash of outputFile with the provided sha256
 * Emits corresponding hashValid or hashInvalid state signals.
 * If no hash is available, emits hashInvalid with an error message.
 */
void MudletInstaller::verifyHash() {
    if (info.sha256.isEmpty()) {
        qDebug() << "No SHA-256 hash available, cannot verify download integrity";
        statusLabel->setText("Could not verify download integrity: SHA-256 hash missing from release");
        emit hashInvalid();
        return;
    }

    statusLabel->setText("Verifying SHA256...");
    statusLabel->repaint();
    qDebug() << "Verifying hash";

    if (!verifyFileSha256(outputFile, info.sha256)) {
        qDebug() << "Checksum verification failed.";
        statusLabel->setText("SHA256 Verification Failed");
        m_diagnosticLog << QString("Error: SHA256 mismatch for file \"%1\".").arg(outputFile);
        m_diagnosticLog << QString("  Expected: %1").arg(info.sha256);
        emit hashInvalid();
    } else {
        qDebug() << "Checksum verification succeeded.";
        emit hashValid();
    }
}


/**
 * @brief Windows install process
 * 
 * @param env 
 * @param exeFilePath
 * @param shortcutCreated
 * @return true If Mudlet was downloaded and installed
 * @return false If any errors during this process
 */
bool installAndRunExe(QProcessEnvironment &env, const QString& exeFilePath, QString& gameName, bool &shortcutCreated) {

    QProcess process;

    process.setProcessEnvironment(env);
    process.start("cmd.exe", {"/C", exeFilePath});
    // Mudlet's installer can take a while on a slow disk or under a virus
    // scanner, so wait longer than QProcess's default 30 seconds, but not
    // forever if it hangs
    constexpr int installTimeoutMs = 2 * 60 * 1000;
    if (!process.waitForFinished(installTimeoutMs)) {
        qWarning() << "Mudlet's installer did not finish:" << process.errorString();
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        qWarning() << "Mudlet's installer failed with exit code" << process.exitCode();
        return false;
    }

#if defined(Q_OS_WIN)
    // Mudlet is installed either way; the game's shortcuts are a convenience
    const QSettings settings(":/resources/launch.ini", QSettings::IniFormat);
    const bool ptb = settings.value("Settings/RELEASE_TYPE").toString() == "PTB";
    shortcutCreated = createGameShortcuts(gameName, ptb);
#else
    Q_UNUSED(gameName)
    Q_UNUSED(shortcutCreated)
#endif

    return true;
}


/**
 * @brief macOS install process
 * 
 * @param env 
 * @param dmgFilePath 
 * @param gameName
 * @param shortcutCreated Set to whether the game's app was made
 * @return true If the dmg was properly mounted, ran, Mudlet.app copied, and dmg cleaned up
 * @return false If any errors during this process
 */
bool installAndRunDmg(QProcessEnvironment &env, const QString& dmgFilePath, const QString& gameName, bool &shortcutCreated) {
    QProcess process;

    // Mount the .dmg file
    QString mountPoint;
    process.start("hdiutil", {"attach", dmgFilePath, "-nobrowse"});
    process.waitForFinished();
    QString output = process.readAllStandardOutput();
    qDebug() << output;

    // Extract the mount point (assumes it's in the last line of the output)
    QStringList lines = output.split('\n');
    for (const QString& line : lines) {
        if (line.contains("/Volumes/")) {
            mountPoint = line.section('\t', -1);
            break;
        }
    }
    if (mountPoint.isEmpty()) {
        qWarning() << "Failed to mount .dmg.";
        return false;
    }
    qDebug() << "Mounted at:" << mountPoint;

    // Copy the application to ~/Applications
    QString appName = "Mudlet.app";
    QString appPath = mountPoint + "/" + appName;
    QString targetDir = QDir::homePath() + "/Applications/";
    QString targetAppPath = targetDir + appName;

    if (QFile::exists(targetAppPath)) {
        qDebug() << "Application already exists at" << targetAppPath << ". Removing it...";
        if (!QFile::remove(targetAppPath)) {
            qWarning() << "Failed to remove existing application, trying recursive delete...";
            if (!QDir(targetAppPath).removeRecursively()) {
                qWarning() << "Failed to recursively remove existing application.";
                process.start("rm", {"-rf", targetAppPath});
                process.waitForFinished();
                if (process.exitCode() != 0) {
                    qWarning() << "Failed to remove application:" << process.readAllStandardError();
                    return false;
                }
            }
            
        }
        qDebug() << "Existing application removed successfully.";
    }

    QDir().mkpath(targetDir); // Ensure the Applications folder exists
    process.start("cp", {"-R", appPath, targetDir});
    process.waitForFinished();
    if (process.exitCode() != 0) {
        qWarning() << "Failed to copy application:" << process.readAllStandardError();
        return false;
    }
    qDebug() << "Application copied to" << targetDir;

#if defined(Q_OS_MACOS)
    // Mudlet is installed either way; the game's app is a convenience
    shortcutCreated = createGameApp(gameName, targetAppPath);
#else
    Q_UNUSED(gameName)
    Q_UNUSED(shortcutCreated)
#endif

    // Unmount the .dmg
    process.start("hdiutil", {"detach", mountPoint});
    process.waitForFinished();
    if (process.exitCode() != 0) {
        qWarning() << "Failed to unmount .dmg:" << process.readAllStandardError();
        return false;
    }
    qDebug() << ".dmg unmounted successfully.";

    // Run the application
    QString appExecutable = targetDir + "/Mudlet.app";
    process.setProcessEnvironment(env);
    process.start("open", {appExecutable});
    process.waitForFinished();
    if (process.exitCode() != 0) {
        qWarning() << "Failed to launch application:" << process.readAllStandardError();
        return false;
    }
    qDebug() << "Application launched successfully.";

    return true;
}


/**
 * @brief Linux install process: keep Mudlet's AppImage where it will stay,
 * and start it.
 *
 * The AppImage goes in ~/.local/share/MudletInstaller (in $XDG_DATA_HOME, if
 * that is set), replacing one an earlier launcher kept there, so it is still
 * there after a reboot, which /tmp, where it used to go, isn't. Nothing else
 * is set up for it: Linux desktops differ, and players there can set Mudlet
 * up as they like.
 *
 * @param env
 * @param tarFilePath
 * @param appImagePath Set to where the AppImage was kept
 * @return true If the AppImage was kept and started
 * @return false If any errors during this process
 */
bool installAndRunAppImage(QProcessEnvironment &env, const QString& tarFilePath, QString& appImagePath) {
    const QString installDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/MudletInstaller";
    if (!QDir().mkpath(installDir)) {
        qWarning() << "Failed to create" << installDir;
        return false;
    }

    // Extracted beside where it is kept, so keeping it is a rename on the same
    // filesystem. The folder goes when this returns.
    QTemporaryDir extractDir(installDir + "/extract-XXXXXX");
    if (!extractDir.isValid()) {
        qWarning() << "Failed to create a folder to extract Mudlet into:" << extractDir.errorString();
        return false;
    }

    QProcess tar;
    tar.start("tar", {"-xf", tarFilePath, "-C", extractDir.path()});
    if (!tar.waitForFinished() || tar.exitStatus() != QProcess::NormalExit || tar.exitCode() != 0) {
        qWarning() << "Failed to extract tar file:" << tar.errorString() << tar.readAllStandardError();
        return false;
    }
    qDebug() << "Tar file extracted to" << extractDir.path();

    // Locate the AppImage file
    const QDir dir(extractDir.path());
    const QStringList appImages = dir.entryList({"*.AppImage"}, QDir::Files);
    if (appImages.isEmpty()) {
        qWarning() << "No AppImage file found in the extracted directory.";
        return false;
    }
    const QString extracted = dir.filePath(appImages.first());
    const QString kept = installDir + "/" + appImages.first();

    // Replace the one an earlier launcher kept. Should that Mudlet be
    // running, it carries on, as Linux keeps a removed file for whoever has
    // it open.
    if (QFileInfo::exists(kept) && !QFile::remove(kept)) {
        qWarning() << "Failed to remove the Mudlet AppImage kept before:" << kept;
        return false;
    }
    if (!QFile::rename(extracted, kept)) {
        qWarning() << "Failed to move the Mudlet AppImage to" << kept;
        return false;
    }
    if (!QFile::setPermissions(kept, QFile::permissions(kept)
                               | QFileDevice::ExeOwner | QFileDevice::ExeUser
                               | QFileDevice::ExeGroup | QFileDevice::ExeOther)) {
        qWarning() << "Failed to make the AppImage executable:" << kept;
        return false;
    }
    appImagePath = kept;
    qDebug() << "Mudlet AppImage kept at" << kept;

    // Detached, as Mudlet runs on after the launcher closes, which would
    // otherwise end it
    QProcess mudlet;
    mudlet.setProgram(kept);
    mudlet.setProcessEnvironment(env);
    if (!mudlet.startDetached()) {
        qWarning() << "Failed to run AppImage:" << mudlet.errorString();
        return false;
    }
    qDebug() << "AppImage launched successfully.";

    return true;
}


/**
 * @brief Platform agnostic install steps.
 * - Sets up MUDLET_PROFILES env variable from launch.ini
 * - Installs autologin file for the wanted profile in users home/.config/Mudlet/<profile>
 * - runs the platform specific installer.
 * 
 * Emits corresponding installComplete or errorOccurred state signal.
 * 
 */
void MudletInstaller::installApplication() {

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();

    // Read the profile from the .ini file
    QString launchProfile = readLaunchProfileFromResource();
    if (launchProfile.isEmpty()) {
        qDebug() << "No launch profile found, skipping autologin file creation...";
    } else {
        // Pass along the launch profile to the environment
        env.insert("MUDLET_PROFILES", launchProfile);

        // Create autologin file for the wanted profile
        QString confDirDefault = QDir::homePath() + 
            QDir::separator() + ".config" +
            QDir::separator() + "mudlet" +
            QDir::separator() + "profiles" + 
            QDir::separator() + launchProfile;
        QDir configDir;
        if (!configDir.mkpath(confDirDefault)) {
            qDebug() << "Failed to create config directory:" << confDirDefault;
        } else {
            // Create the autologin file
            QString autologinFilePath = confDirDefault + QDir::separator() + "autologin";
            QFile autologinFile(autologinFilePath);

            // A constant equivalent to QDataStream::Qt_5_12 needed in several places
            // which can't be pulled from Qt as it is not going to be defined for older
            // versions:
            static const int scmQDataStreamFormat_5_12 = 18;

            if (autologinFile.open(QIODevice::WriteOnly)) {
                QDataStream out(&autologinFile);
                
                // Set the same data stream version that Mudlet uses for reading
                if (QVersionNumber::fromString(qVersion()) >= QVersionNumber(5, 13, 0)) {
                    out.setVersion(scmQDataStreamFormat_5_12);
                }

                QString autologinData = QString::number(Qt::Checked);
                out << autologinData;
                
                autologinFile.close();
                qDebug() << "Autologin file created successfully:" << autologinFilePath;
            } else {
                qWarning() << "Failed to create autologin file:" << autologinFilePath << autologinFile.errorString();
            }
        }
    }

    statusLabel->setText(QString("Installing %1").arg(info.appName));
    statusLabel->repaint();

    bool installSuccess = false;
    
    // Install the application
    bool shortcutCreated = false;
    QString appImagePath;
#if defined(Q_OS_WIN)
    installSuccess = installAndRunExe(env, outputFile, launchProfile, shortcutCreated);
#elif defined(Q_OS_MAC)
    installSuccess = installAndRunDmg(env, outputFile, launchProfile, shortcutCreated);
#elif defined(Q_OS_LINUX)
    installSuccess = installAndRunAppImage(env, outputFile, appImagePath);
#endif

    if (!installSuccess) {
        emit errorOccurred();
    } else {
        QString labelString = QString("%1 has been installed! You can now delete the MudletInstaller-%1 app.").arg(launchProfile);

        if (shortcutCreated) {
#if defined(Q_OS_WIN)
            labelString += QString("\nTo play again, use the %1 shortcut on your desktop or in the Start menu.").arg(launchProfile);
#elif defined(Q_OS_MAC)
            labelString += QString("\nTo play again, open the %1 app, in the Applications folder in your home folder.").arg(launchProfile);
#endif
        }
        if (!appImagePath.isEmpty()) {
            QString shownPath = appImagePath;
            if (shownPath.startsWith(QDir::homePath() + "/")) {
                shownPath.replace(0, QDir::homePath().size(), "~");
            }
            labelString += QString("\nTo play again, run Mudlet from %1.").arg(shownPath);
        }

        statusLabel->setText(labelString);
        statusLabel->repaint();

        QTimer::singleShot(5000, [this]() {
            emit installComplete();
        });
    }
    
}


/**
 * @brief Simple error handler.
 * For now, just set the status label to a generic error message.
 * 
 */
void MudletInstaller::handleError() {
    qDebug() << "Handling error state";

    QString errorMessage = statusLabel->text();
    if (errorMessage.isEmpty() || errorMessage == "Preparing to download...") {
        errorMessage = "An unexpected error occurred during installation.";
    }

    QMessageBox msgBox(progressWindow);
    msgBox.setWindowTitle("Installation Error");
    msgBox.setText(errorMessage);
    msgBox.setIcon(QMessageBox::Critical);

    if (!m_diagnosticLog.isEmpty()) {
        QString details = "Diagnostic information (include when reporting bugs):\n\n";
        details += m_diagnosticLog.join('\n');
        msgBox.setDetailedText(details);
    }

    msgBox.exec();

    emit finished();
}


/**
 * @brief Final state machine step. Deletes the downloaded file.
 * 
 */
void MudletInstaller::cleanup() {
    qDebug() << "Cleaning up";
    if (QFile::exists(outputFile)) {
        if (!QFile::remove(outputFile)) {
            qDebug() << "Error removing" << outputFile << "during cleanup";
        } else {
            qDebug() << "Removed" << outputFile;
        }
    }
    progressWindow->close();
}


/**
 * @brief Handle download retry logic
 * Decides whether to retry the download or give up based on retry count
 */
void MudletInstaller::retryDownload() {
    qDebug() << "Retry state entered, retry count:" << retryCount;
    
    if (retryCount < MAX_RETRIES) {
        retryCount++;
        statusLabel->setText(QString("Retrying download... (attempt %1/%2)")
            .arg(retryCount + 1)
            .arg(MAX_RETRIES + 1));
        statusLabel->repaint();
        
        qDebug() << "Attempting retry" << retryCount << "of" << MAX_RETRIES;
        
        // Short delay before retrying
        QTimer::singleShot(1000, [this]() {
            emit fileNotExists(); // This will trigger transition back to download state
        });
    } else {
        qDebug() << "Max retries reached, giving up";
        statusLabel->setText("Download failed after maximum retries");
        m_diagnosticLog << QString("Error: Download failed after %1 retries.").arg(MAX_RETRIES);
        emit errorOccurred(); // This will trigger transition to error state
    }
}
