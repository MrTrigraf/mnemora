#include "gitservice.h"
#include "fileio.h"
#include "vaultutils.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr int MaxDiffBytes = 256 * 1024;
constexpr int MaxStatusBytes = 8 * 1024 * 1024;
constexpr int MaxAskpassConnections = 8;
constexpr int MaxAskpassBufferBytes = 64 * 1024 + 1024;
constexpr int AskpassTimeoutMs = 120000;

QString trustedGitExecutable()
{
    static const QStringList candidates{
        QStringLiteral("/usr/bin/git"),
        QStringLiteral("/bin/git"),
        QStringLiteral("/usr/local/bin/git")
    };
    for (const QString &candidate : candidates) {
        struct stat st{};
        if (::stat(QFile::encodeName(candidate).constData(), &st) != 0)
            continue;
        if (!S_ISREG(st.st_mode) || st.st_uid != 0)
            continue;
        if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0)
            continue;
        if (::access(QFile::encodeName(candidate).constData(), X_OK) != 0)
            continue;
        return candidate;
    }
    return {};
}

bool takeFields(const QByteArray &line, int count, QList<QByteArray> *parts, QByteArray *rest)
{
    parts->clear();
    int pos = 0;
    for (int i = 0; i < count; ++i) {
        const int space = line.indexOf(' ', pos);
        if (space < 0)
            return false;
        parts->append(line.mid(pos, space - pos));
        pos = space + 1;
    }
    *rest = line.mid(pos);
    return true;
}

QString decodePath(const QByteArray &path)
{
    return QString::fromUtf8(path);
}

} // namespace

GitService::GitService(QObject *parent) : QObject(parent)
{
    m_gitExecutable = trustedGitExecutable();
    m_statusTimer.setSingleShot(true);
    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        if (m_vaultRoot.isEmpty())
            return;
        if (m_statusJobQueued) {
            m_statusDirty = true;
            return;
        }
        enqueueStatusJob();
    });

    m_askpassServer.setSocketOptions(QLocalServer::UserAccessOption);
    m_askpassServer.setMaxPendingConnections(MaxAskpassConnections);
    m_askpassToken = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    for (int attempt = 0; attempt < 4 && !m_askpassServer.isListening(); ++attempt) {
        const QString name = QStringLiteral("mnemora-askpass-%1-%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate64(), 8, 16);
        QLocalServer::removeServer(name);
        if (m_askpassServer.listen(name)) {
            const QString socketPath = m_askpassServer.fullServerName();
            if (!socketPath.isEmpty()) {
                QFile::setPermissions(socketPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            }
            break;
        }
    }
    connect(&m_askpassServer, &QLocalServer::newConnection, this, &GitService::onAskpassConnection);
    m_askpassTimeout.setSingleShot(true);
    m_askpassTimeout.setInterval(AskpassTimeoutMs);
    connect(&m_askpassTimeout, &QTimer::timeout, this, &GitService::onAskpassTimeout);
}

GitService::~GitService()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(500);
    }
    closeAskpassSockets();
    if (m_askpassServer.isListening())
        m_askpassServer.close();
}

void GitService::setVaultRoot(const QString &rootPath)
{
    QString clean = rootPath.isEmpty()
                        ? QString()
                        : QDir::cleanPath(QFileInfo(rootPath).absoluteFilePath());
    if (!clean.isEmpty()) {
        const QFileInfo rootInfo(clean);
        const QString canonical = rootInfo.canonicalFilePath();
        if (!canonical.isEmpty() && rootInfo.isDir())
            clean = canonical;
    }
    if (clean == m_vaultRoot) {
        if (!clean.isEmpty())
            refresh();
        return;
    }
    resetForVault();
    m_vaultRoot = clean;
    if (!m_vaultRoot.isEmpty())
        scheduleStatusRefresh(0);
}

void GitService::resetForVault()
{
    ++m_diffRequestId;
    if (m_process) {
        QProcess *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        process->kill();
        process->deleteLater();
    }
    m_processCallback = nullptr;
    m_processOut.clear();
    m_processErr.clear();
    m_processTruncated = false;
    m_queue.clear();
    m_currentJobActive = false;
    m_currentJobUser = false;
    m_pendingUserJobs = 0;
    m_busy = false;
    emit busyChanged();

    m_statusTimer.stop();
    m_statusJobQueued = false;
    m_statusDirty = false;

    const bool hadRepository = m_repository;
    clearRepositoryState();
    if (hadRepository)
        emit repositoryChanged();
    emit statusChanged();

    const bool hadDiff = m_diffLoading || !m_diffText.isEmpty() || !m_diffError.isEmpty()
                         || m_diffBinary || m_diffTooLarge;
    m_diffPath.clear();
    m_diffState.clear();
    m_diffText.clear();
    m_diffLoading = false;
    m_diffBinary = false;
    m_diffTooLarge = false;
    m_diffError.clear();
    if (hadDiff)
        emit diffChanged();

    const bool hadAskpass = m_askpassVisible;
    closeAskpassSockets();
    m_askpassVisible = false;
    m_askpassPrompt.clear();
    m_askpassPassword = false;
    m_askpassYesNo = false;
    if (hadAskpass)
        emit askpassChanged();
}

void GitService::clearRepositoryState()
{
    m_repository = false;
    m_repoRoot.clear();
    m_gitDir.clear();
    m_vaultPrefix.clear();
    m_mergeInProgress = false;
    m_branch.clear();
    m_changeCount = 0;
    m_stagedCount = 0;
    m_unstagedCount = 0;
    m_conflictedCount = 0;
    m_ahead = 0;
    m_behind = 0;
    m_changes.clear();
}

void GitService::notifyVaultChanged()
{
    if (!m_repository)
        scheduleStatusRefresh(200);
    else
        scheduleStatusRefresh(150);
}

void GitService::refresh()
{
    if (m_vaultRoot.isEmpty())
        return;
    scheduleStatusRefresh(0);
}

void GitService::scheduleStatusRefresh(int delayMs)
{
    if (m_vaultRoot.isEmpty())
        return;
    m_statusTimer.start(qMax(0, delayMs));
}

void GitService::enqueueStatusJob()
{
    if (m_vaultRoot.isEmpty()) {
        m_statusJobQueued = false;
        return;
    }
    m_statusJobQueued = true;
    const bool detect = !m_repository || m_repoRoot.isEmpty();
    enqueueJob([this, detect] {
        auto finishStatus = [this] {
            m_statusJobQueued = false;
            const bool dirty = m_statusDirty;
            m_statusDirty = false;
            finishJob();
            if (dirty)
                scheduleStatusRefresh(0);
        };
        if (detect) {
            runDetection(finishStatus);
        } else {
            runSafetyCheck([this, finishStatus](bool safe, const QString &reason) {
                if (!safe) {
                    emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                    finishStatus();
                    return;
                }
                runStatusCommand(finishStatus);
            });
        }
    }, false);
}

void GitService::enqueueUserJob(std::function<void()> run)
{
    ++m_pendingUserJobs;
    updateBusy();
    enqueueJob(std::move(run), true);
}

void GitService::enqueueJob(std::function<void()> run, bool user)
{
    m_queue.enqueue(QueuedJob{std::move(run), user});
    pumpQueue();
}

void GitService::pumpQueue()
{
    if (m_currentJobActive || m_process)
        return;
    if (m_queue.isEmpty())
        return;
    QueuedJob job = m_queue.dequeue();
    m_currentJobActive = true;
    m_currentJobUser = job.user;
    job.run();
}

void GitService::finishJob()
{
    if (m_process) {
        QProcess *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        process->kill();
        process->deleteLater();
    }
    m_processCallback = nullptr;
    m_currentJobActive = false;
    if (m_currentJobUser) {
        m_currentJobUser = false;
        if (m_pendingUserJobs > 0)
            --m_pendingUserJobs;
        updateBusy();
    }
    pumpQueue();
}

void GitService::updateBusy()
{
    const bool busy = m_pendingUserJobs > 0;
    if (busy == m_busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

QProcessEnvironment GitService::processEnvironment() const
{
    QProcessEnvironment env;
    const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
    const QStringList keys = system.keys();
    for (const QString &key : keys) {
        if (key.startsWith(QStringLiteral("GIT_"))
            || key.startsWith(QStringLiteral("MNEMORA_ASKPASS_"))
            || key == QStringLiteral("SSH_ASKPASS")
            || key == QStringLiteral("SSH_ASKPASS_REQUIRE")) {
            continue;
        }
        env.insert(key, system.value(key));
    }
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    env.insert(QStringLiteral("LANG"), QStringLiteral("C"));
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    env.insert(QStringLiteral("GIT_PAGER"), QStringLiteral("cat"));
    env.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    env.insert(QStringLiteral("GIT_MERGE_AUTOEDIT"), QStringLiteral("no"));
    env.insert(QStringLiteral("MNEMORA_ASKPASS_MODE"), QStringLiteral("1"));
    if (m_askpassServer.isListening()) {
        env.insert(QStringLiteral("MNEMORA_ASKPASS_SOCKET"), m_askpassServer.serverName());
        env.insert(QStringLiteral("MNEMORA_ASKPASS_TOKEN"), QString::fromLatin1(m_askpassToken));
        QString self = QCoreApplication::applicationFilePath();
        if (QFileInfo(self).fileName() == QStringLiteral("mnemora_tests")) {
            const QString override = system.value(QStringLiteral("MNEMORA_ASKPASS_PROGRAM"));
            if (!override.isEmpty())
                self = override;
        }
        env.insert(QStringLiteral("GIT_ASKPASS"), self);
        env.insert(QStringLiteral("SSH_ASKPASS"), self);
        env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
    }
    return env;
}

void GitService::runProcess(const QStringList &args, int maxBytes,
                            std::function<void(const ProcessResult &)> callback,
                            const QString &workingDir)
{
    if (m_process) {
        ProcessResult busy;
        busy.error = QStringLiteral("Git process already running.");
        if (callback)
            callback(busy);
        return;
    }
    if (m_gitExecutable.isEmpty()) {
        ProcessResult missing;
        missing.failedToStart = true;
        missing.error = QStringLiteral("Trusted git executable not found.");
        if (callback)
            callback(missing);
        return;
    }
    m_processOut.clear();
    m_processErr.clear();
    m_processTruncated = false;
    m_processMaxBytes = maxBytes;
    m_processCallback = std::move(callback);

    QStringList safeArgs;
    safeArgs << QStringLiteral("-c") << QStringLiteral("core.fsmonitor=false")
             << QStringLiteral("-c") << QStringLiteral("core.hooksPath=/dev/null")
             << QStringLiteral("-c") << QStringLiteral("core.sshCommand=ssh")
             << QStringLiteral("-c") << QStringLiteral("core.attributesFile=/dev/null")
             << QStringLiteral("-c") << QStringLiteral("protocol.ext.allow=never")
             << QStringLiteral("-c") << QStringLiteral("protocol.file.allow=never")
             << QStringLiteral("-c") << QStringLiteral("core.pager=cat");
    safeArgs << args;

    QProcess *process = new QProcess(this);
    m_process = process;
    process->setProcessEnvironment(processEnvironment());
    process->setWorkingDirectory(workingDir.isEmpty() ? m_repoRoot : workingDir);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        appendProcessOutput(process);
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, process] {
        appendProcessError(process);
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int exitCode, QProcess::ExitStatus status) {
                completeProcess(exitCode, status == QProcess::NormalExit, QString());
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_process == process)
            completeProcess(-1, false, process->errorString());
    });
    process->start(m_gitExecutable, safeArgs);
}

void GitService::appendProcessOutput(QProcess *process)
{
    QByteArray chunk = process->readAllStandardOutput();
    if (chunk.isEmpty())
        return;
    if (m_processMaxBytes > 0 && m_processOut.size() + chunk.size() > m_processMaxBytes) {
        const int remaining = qMax(0, m_processMaxBytes - m_processOut.size());
        if (remaining > 0)
            m_processOut.append(chunk.left(remaining));
        m_processTruncated = true;
        if (m_process == process)
            process->kill();
        return;
    }
    m_processOut.append(chunk);
}

void GitService::appendProcessError(QProcess *process)
{
    QByteArray chunk = process->readAllStandardError();
    if (chunk.isEmpty())
        return;
    constexpr int MaxErrorBytes = 128 * 1024;
    if (m_processErr.size() + chunk.size() > MaxErrorBytes) {
        const int remaining = qMax(0, MaxErrorBytes - m_processErr.size());
        if (remaining > 0)
            m_processErr.append(chunk.left(remaining));
        return;
    }
    m_processErr.append(chunk);
}

void GitService::completeProcess(int exitCode, bool normalExit, const QString &errorString)
{
    QProcess *process = m_process;
    if (!process)
        return;
    appendProcessOutput(process);
    appendProcessError(process);
    m_process = nullptr;
    process->disconnect(this);
    process->deleteLater();

    ProcessResult result;
    result.exitCode = normalExit ? exitCode : -1;
    result.failedToStart = !errorString.isEmpty();
    result.truncated = m_processTruncated;
    result.out = m_processOut;
    result.err = m_processErr;
    result.error = errorString;
    if (!normalExit && errorString.isEmpty() && result.err.isEmpty())
        result.err = "Git process terminated.";

    auto callback = std::move(m_processCallback);
    m_processCallback = nullptr;
    if (callback)
        callback(result);
}

void GitService::runDetection(std::function<void()> done)
{
    runProcess({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"),
                QStringLiteral("--absolute-git-dir")},
               65536,
               [this, done](const ProcessResult &result) {
                   if (result.failedToStart || result.exitCode != 0) {
                       const bool had = m_repository;
                       clearRepositoryState();
                       if (had)
                           emit repositoryChanged();
                       emit statusChanged();
                       done();
                       return;
                   }
                   const QStringList lines = QString::fromUtf8(result.out)
                                                 .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                   if (lines.size() < 2) {
                       const bool had = m_repository;
                       clearRepositoryState();
                       if (had)
                           emit repositoryChanged();
                       emit statusChanged();
                       done();
                       return;
                   }
                   QString repo = QDir::cleanPath(lines.at(0).trimmed());
                   const QString canonical = QFileInfo(repo).canonicalFilePath();
                   if (!canonical.isEmpty())
                       repo = canonical;
                   QString gitDirRaw = lines.at(1).trimmed();
                   if (QDir::isRelativePath(gitDirRaw))
                       gitDirRaw = QDir(repo).absoluteFilePath(gitDirRaw);
                   const QString gitDir = QDir::cleanPath(gitDirRaw);
                   if (repo.isEmpty() || !QFileInfo(repo).isDir()) {
                       const bool had = m_repository;
                       clearRepositoryState();
                       if (had)
                           emit repositoryChanged();
                       emit statusChanged();
                       done();
                       return;
                   }

                   QString relative = QDir(repo).relativeFilePath(m_vaultRoot);
                   QString prefix;
                   if (!relative.isEmpty() && relative != QStringLiteral(".")
                       && !relative.startsWith(QStringLiteral(".."))
                       && !QDir::isAbsolutePath(relative)) {
                       prefix = relative;
                   }
                   const bool changed = !m_repository || m_repoRoot != repo;
                   m_repository = true;
                   m_repoRoot = repo;
                   m_gitDir = gitDir;
                   m_vaultPrefix = prefix;
                   if (changed)
                       emit repositoryChanged();
                   runSafetyCheck([this, done](bool safe, const QString &reason) {
                       if (!safe) {
                           emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                           done();
                           return;
                       }
                       runStatusCommand(done);
                   });
               },
               m_vaultRoot);
}

void GitService::runStatusQuery(std::function<void(const StatusInfo &)> callback)
{
    runProcess({QStringLiteral("status"), QStringLiteral("--porcelain=v2"),
                QStringLiteral("--branch"), QStringLiteral("-z")},
               MaxStatusBytes,
               [this, callback](const ProcessResult &result) {
                   if (result.failedToStart || result.exitCode != 0) {
                       callback(StatusInfo{});
                       return;
                   }
                   callback(parseStatus(result.out));
               },
               m_repoRoot);
}

void GitService::runStatusCommand(std::function<void()> done)
{
    runStatusQuery([this, done](const StatusInfo &status) {
        applyStatus(status);
        done();
    });
}

QString GitService::pathToVault(const QString &repoPath) const
{
    if (repoPath.isEmpty())
        return {};
    if (m_vaultPrefix.isEmpty())
        return repoPath;
    const QString prefix = m_vaultPrefix + QLatin1Char('/');
    if (repoPath.startsWith(prefix))
        return repoPath.mid(prefix.size());
    return {};
}

bool GitService::isInVaultScope(const QString &repoPath) const
{
    if (repoPath.isEmpty())
        return false;
    if (m_vaultPrefix.isEmpty())
        return true;
    return repoPath == m_vaultPrefix
           || repoPath.startsWith(m_vaultPrefix + QLatin1Char('/'));
}

bool GitService::findCurrentChange(const QString &path, const QString &state,
                                   const QString &fromPath, QString *validatedPath,
                                   QString *validatedFromPath) const
{
    if (path.isEmpty())
        return false;
    for (const QVariant &value : m_changes) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("path")).toString() != path)
            continue;
        if (!state.isEmpty() && entry.value(QStringLiteral("state")).toString() != state)
            continue;
        const QString entryFrom = entry.value(QStringLiteral("fromPath")).toString();
        if (!fromPath.isEmpty() && entryFrom != fromPath)
            continue;
        if (entry.value(QStringLiteral("vaultPath")).toString().isEmpty())
            continue;
        if (!isInVaultScope(path))
            continue;
        if (validatedPath)
            *validatedPath = path;
        if (validatedFromPath)
            *validatedFromPath = entryFrom;
        return true;
    }
    return false;
}

QString GitService::unsafeConfigReason(const QByteArray &configList) const
{
    const QList<QByteArray> entries = configList.split('\0');
    for (const QByteArray &entry : entries) {
        if (entry.isEmpty())
            continue;
        const int newline = entry.indexOf('\n');
        const QByteArray keyBytes = newline >= 0 ? entry.left(newline) : entry;
        const QByteArray valueBytes = newline >= 0 ? entry.mid(newline + 1) : QByteArray();
        const QString key = QString::fromUtf8(keyBytes).trimmed().toLower();
        const QString value = QString::fromUtf8(valueBytes).trimmed();
        if (key.isEmpty() || value.isEmpty())
            continue;
        bool unsafe = false;
        if (key.startsWith(QStringLiteral("filter."))
            && (key.endsWith(QStringLiteral(".clean"))
                || key.endsWith(QStringLiteral(".smudge"))
                || key.endsWith(QStringLiteral(".process")))) {
            unsafe = true;
        } else if (key.startsWith(QStringLiteral("merge."))
                   && key.endsWith(QStringLiteral(".driver"))) {
            unsafe = true;
        } else if (key == QStringLiteral("gpg.program")
                   || key == QStringLiteral("gpg.ssh.program")
                   || (key.startsWith(QStringLiteral("gpg."))
                       && key.endsWith(QStringLiteral(".program")))) {
            unsafe = true;
        } else if (key.startsWith(QStringLiteral("credential."))
                   && key.endsWith(QStringLiteral(".helper"))) {
            unsafe = true;
        } else if (key == QStringLiteral("diff.external")
                   || (key.startsWith(QStringLiteral("diff."))
                       && (key.endsWith(QStringLiteral(".command"))
                           || key.endsWith(QStringLiteral(".textconv"))))) {
            unsafe = true;
        } else if (key == QStringLiteral("include.path")
                   || (key.startsWith(QStringLiteral("includeif."))
                       && key.endsWith(QStringLiteral(".path")))) {
            unsafe = true;
        }
        if (unsafe)
            return key;
    }
    return {};
}

QString GitService::unsafeAttributesReason() const
{
    if (m_repoRoot.isEmpty() || m_gitDir.isEmpty())
        return {};
    const QString repoRoot = QFileInfo(m_repoRoot).canonicalFilePath().isEmpty()
                                 ? m_repoRoot
                                 : QFileInfo(m_repoRoot).canonicalFilePath();
    const QString vaultRoot = QFileInfo(m_vaultRoot).canonicalFilePath().isEmpty()
                                  ? m_vaultRoot
                                  : QFileInfo(m_vaultRoot).canonicalFilePath();
    QStringList files;
    files.append(QDir::cleanPath(m_gitDir + QStringLiteral("/info/attributes")));

    QStringList dirs;
    if (VaultUtils::pathInside(vaultRoot, repoRoot)) {
        dirs.append(repoRoot);
        if (vaultRoot != repoRoot) {
            const QStringList parts = vaultRoot.mid(repoRoot.size() + 1)
                                          .split(QLatin1Char('/'), Qt::SkipEmptyParts);
            QString current = repoRoot;
            for (const QString &part : parts) {
                current += QLatin1Char('/') + part;
                dirs.append(current);
            }
        }
    } else {
        dirs.append(vaultRoot);
    }
    for (const QString &dir : dirs)
        files.append(QDir::cleanPath(dir + QStringLiteral("/.gitattributes")));

    QSet<QString> visited;
    std::function<void(const QString &, int)> walk = [&](const QString &dirPath, int depth) {
        if (depth > 64 || files.size() >= 4096)
            return;
        const QFileInfo dirInfo(dirPath);
        const QString canonical = dirInfo.canonicalFilePath();
        if (canonical.isEmpty() || !dirInfo.isDir() || visited.contains(canonical))
            return;
        visited.insert(canonical);
        const QFileInfoList entries = QDir(dirPath).entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &entry : entries) {
            if (files.size() >= 4096)
                return;
            if (entry.fileName() == QStringLiteral(".git"))
                continue;
            struct stat st{};
            if (!VaultUtils::lstatPath(entry.absoluteFilePath(), &st))
                continue;
            if (entry.fileName() == QStringLiteral(".gitattributes")) {
                files.append(entry.absoluteFilePath());
                continue;
            }
            if (S_ISDIR(st.st_mode))
                walk(entry.absoluteFilePath(), depth + 1);
        }
    };
    walk(vaultRoot, 0);

    files.removeDuplicates();
    for (const QString &filePath : files) {
        struct stat st{};
        if (!VaultUtils::lstatPath(filePath, &st))
            continue;
        if (S_ISLNK(st.st_mode))
            return QStringLiteral("symlink %1").arg(filePath);
        if (!S_ISREG(st.st_mode))
            continue;
        const FileIO::ReadResult read = FileIO::readFile(filePath, VaultUtils::MaxControlFileBytes);
        if (read.status != FileIO::ReadStatus::Ok)
            return QStringLiteral("unreadable %1").arg(filePath);
        const QStringList lines = QString::fromUtf8(read.bytes).split(QLatin1Char('\n'));
        for (const QString &rawLine : lines) {
            QString line = rawLine.trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                continue;
            const int hash = line.indexOf(QLatin1Char('#'));
            if (hash >= 0)
                line = line.left(hash).trimmed();
            const QStringList tokens = line.split(QRegularExpression(QStringLiteral("\\s+")),
                                                  Qt::SkipEmptyParts);
            if (tokens.size() < 2)
                continue;
            for (int i = 1; i < tokens.size(); ++i) {
                const QString token = tokens.at(i);
                bool unsafe = false;
                if (token == QStringLiteral("filter")
                    || token.startsWith(QStringLiteral("filter="))) {
                    unsafe = true;
                } else if (token == QStringLiteral("merge")) {
                    unsafe = true;
                } else if (token.startsWith(QStringLiteral("merge="))) {
                    const QString value = token.mid(6).toLower();
                    if (value != QStringLiteral("text") && value != QStringLiteral("binary")
                        && value != QStringLiteral("union")) {
                        unsafe = true;
                    }
                } else if (token.startsWith(QStringLiteral("diff="))
                           && token.size() > 5) {
                    unsafe = true;
                }
                if (unsafe) {
                    return QStringLiteral("%1: %2").arg(filePath, token);
                }
            }
        }
    }
    return {};
}

void GitService::runSafetyCheck(std::function<void(bool, const QString &)> callback)
{
    if (!m_repository || m_repoRoot.isEmpty()) {
        callback(true, QString());
        return;
    }
    runProcess({QStringLiteral("config"), QStringLiteral("--local"),
                QStringLiteral("--no-includes"), QStringLiteral("--list"), QStringLiteral("-z")},
               4 * 1024 * 1024,
               [this, callback](const ProcessResult &result) {
                   if (result.failedToStart || result.exitCode != 0 || result.truncated) {
                       callback(false, summarizeError(result.err));
                       return;
                   }
                   const QString configReason = unsafeConfigReason(result.out);
                   if (!configReason.isEmpty()) {
                       callback(false, QStringLiteral("unsafe config: ") + configReason);
                       return;
                   }
                   const QString attrReason = unsafeAttributesReason();
                   if (!attrReason.isEmpty()) {
                       callback(false, QStringLiteral("unsafe attributes: ") + attrReason);
                       return;
                   }
                   callback(true, QString());
               },
               m_repoRoot);
}

GitService::StatusInfo GitService::parseStatus(const QByteArray &data) const
{
    StatusInfo status;
    status.merge = !m_gitDir.isEmpty()
                   && QFileInfo::exists(m_gitDir + QStringLiteral("/MERGE_HEAD"));

    const QList<QByteArray> fields = data.split('\0');
    auto addChange = [&](const QString &path, const QString &fromPath,
                         const QString &state, const QString &code) {
        if (path.isEmpty())
            return;
        if (!isInVaultScope(path))
            return;
        if (!fromPath.isEmpty() && !isInVaultScope(fromPath))
            return;
        ChangeEntry entry;
        entry.path = path;
        entry.fromPath = fromPath;
        entry.state = state;
        entry.code = code;
        entry.vaultPath = pathToVault(path);
        if (entry.vaultPath.isEmpty())
            return;
        bool relOk = false;
        const QString cleanVaultRel = VaultUtils::cleanRelPath(entry.vaultPath, &relOk);
        if (!relOk || cleanVaultRel.isEmpty())
            return;
        entry.vaultPath = cleanVaultRel;
        const QString resolved = VaultUtils::resolveInsideRoot(m_vaultRoot, entry.vaultPath, false);
        if (!resolved.isEmpty()) {
            struct stat st{};
            entry.openable = ::stat(QFile::encodeName(resolved).constData(), &st) == 0
                             && S_ISREG(st.st_mode);
        }
        status.changes.append(entry);
        if (state == QStringLiteral("staged")) {
            ++status.staged;
        } else {
            ++status.unstaged;
            if (state == QStringLiteral("conflict"))
                ++status.conflicts;
        }
    };

    for (int i = 0; i < fields.size(); ++i) {
        const QByteArray line = fields.at(i);
        if (line.isEmpty())
            continue;
        if (line.startsWith("# branch.head ")) {
            const QString head = QString::fromUtf8(line.mid(14)).trimmed();
            status.branch = head == QStringLiteral("(detached)") ? QStringLiteral("detached") : head;
            continue;
        }
        if (line.startsWith("# branch.ab ")) {
            const QList<QByteArray> parts = line.mid(12).split(' ');
            for (const QByteArray &part : parts) {
                bool ok = false;
                if (part.startsWith('+')) {
                    const int value = part.mid(1).toInt(&ok);
                    if (ok)
                        status.ahead = qMax(0, value);
                } else if (part.startsWith('-')) {
                    const int value = part.mid(1).toInt(&ok);
                    if (ok)
                        status.behind = qMax(0, value);
                }
            }
            continue;
        }
        if (line.startsWith("#")) {
            continue;
        }
        if (line.startsWith("1 ") || line.startsWith("2 ") || line.startsWith("u ")) {
            const QChar kind = QLatin1Char(line.at(0));
            const int count = kind == QLatin1Char('1') ? 8
                              : kind == QLatin1Char('2') ? 9 : 10;
            QList<QByteArray> parts;
            QByteArray rest;
            if (!takeFields(line, count, &parts, &rest))
                continue;
            const QByteArray xy = parts.value(1);
            const char x = xy.size() > 0 ? xy.at(0) : '.';
            const char y = xy.size() > 1 ? xy.at(1) : '.';
            const QString path = decodePath(rest);
            QString fromPath;
            if (kind == QLatin1Char('2')) {
                if (i + 1 < fields.size())
                    fromPath = decodePath(fields.at(++i));
            }
            if (kind == QLatin1Char('u')) {
                addChange(path, QString(), QStringLiteral("conflict"), QStringLiteral("!"));
                continue;
            }
            if (x != '.' && x != ' ')
                addChange(path, fromPath, QStringLiteral("staged"), QString(QChar(x)));
            if (y != '.' && y != ' ')
                addChange(path, fromPath, QStringLiteral("unstaged"), QString(QChar(y)));
        } else if (line.startsWith("? ")) {
            addChange(decodePath(line.mid(2)), QString(), QStringLiteral("untracked"),
                      QStringLiteral("?"));
        }
    }

    auto order = [](const QString &state) {
        if (state == QStringLiteral("conflict"))
            return 0;
        if (state == QStringLiteral("staged"))
            return 1;
        if (state == QStringLiteral("unstaged"))
            return 2;
        return 3;
    };
    std::stable_sort(status.changes.begin(), status.changes.end(),
                     [&order](const ChangeEntry &a, const ChangeEntry &b) {
                         const int oa = order(a.state);
                         const int ob = order(b.state);
                         if (oa != ob)
                             return oa < ob;
                         const int cmp = QString::compare(a.path, b.path, Qt::CaseInsensitive);
                         if (cmp != 0)
                             return cmp < 0;
                         return a.state < b.state;
                     });
    return status;
}

void GitService::applyStatus(const StatusInfo &status)
{
    m_branch = status.branch;
    m_stagedCount = status.staged;
    m_unstagedCount = status.unstaged;
    m_conflictedCount = status.conflicts;
    m_ahead = status.ahead;
    m_behind = status.behind;
    m_mergeInProgress = status.merge;
    m_changeCount = status.changes.size();

    QVariantList list;
    list.reserve(status.changes.size());
    for (const ChangeEntry &entry : status.changes) {
        QVariantMap map;
        map.insert(QStringLiteral("key"),
                   entry.state + QLatin1Char(':') + entry.path + QLatin1Char(':') + entry.fromPath);
        map.insert(QStringLiteral("path"), entry.path);
        map.insert(QStringLiteral("fromPath"), entry.fromPath);
        map.insert(QStringLiteral("displayPath"),
                   entry.fromPath.isEmpty()
                       ? entry.path
                       : entry.fromPath + QStringLiteral(" \u2192 ") + entry.path);
        map.insert(QStringLiteral("state"), entry.state);
        map.insert(QStringLiteral("code"), entry.code);
        map.insert(QStringLiteral("vaultPath"), entry.vaultPath);
        map.insert(QStringLiteral("openable"), entry.openable);
        list.append(map);
    }
    m_changes = list;
    bool diffLive = m_diffPath.isEmpty();
    for (const ChangeEntry &entry : status.changes) {
        if (entry.path == m_diffPath && entry.state == m_diffState) {
            diffLive = true;
            break;
        }
    }
    if (!diffLive) {
        ++m_diffRequestId;
        const bool hadDiff = m_diffLoading || !m_diffText.isEmpty() || !m_diffError.isEmpty()
                             || m_diffBinary || m_diffTooLarge;
        m_diffPath.clear();
        m_diffState.clear();
        m_diffText.clear();
        m_diffLoading = false;
        m_diffBinary = false;
        m_diffTooLarge = false;
        m_diffError.clear();
        if (hadDiff)
            emit diffChanged();
    }
    emit statusChanged();
}

QString GitService::summarizeError(const QByteArray &error) const
{
    QStringList lines;
    const QString text = QString::fromUtf8(error);
    const QStringList raw = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                       Qt::SkipEmptyParts);
    for (const QString &line : raw) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty())
            lines.append(trimmed);
    }
    if (lines.isEmpty())
        return {};
    QString summary = lines.mid(qMax(0, lines.size() - 2)).join(QStringLiteral(" "));
    if (summary.size() > 400)
        summary = summary.left(399) + QStringLiteral("\u2026");
    return summary;
}

void GitService::reportProcessError(const QString &key, const ProcessResult &result)
{
    if (result.failedToStart) {
        const QString detail = result.error.isEmpty() ? QStringLiteral("git") : result.error;
        emit errorOccurred(QStringLiteral("error.git.not_installed"), detail);
        return;
    }
    emit errorOccurred(key, summarizeError(result.err));
}

void GitService::loadDiff(const QString &path, const QString &state, const QString &fromPath)
{
    const quint64 requestId = ++m_diffRequestId;
    m_diffPath = path;
    m_diffState = state;
    m_diffText.clear();
    m_diffLoading = true;
    m_diffBinary = false;
    m_diffTooLarge = false;
    m_diffError.clear();
    emit diffChanged();

    QString validatedPath;
    QString validatedFrom;
    if (!m_repository || path.isEmpty()
        || !findCurrentChange(path, state, fromPath, &validatedPath, &validatedFrom)) {
        m_diffLoading = false;
        if (m_repository && !path.isEmpty())
            m_diffError = QStringLiteral("File is not in the current status.");
        emit diffChanged();
        return;
    }

    enqueueJob([this, validatedPath, state, validatedFrom, requestId] {
        auto finish = [this, requestId] {
            if (requestId == m_diffRequestId) {
                m_diffLoading = false;
                emit diffChanged();
            }
            finishJob();
        };

        runSafetyCheck([this, validatedPath, state, validatedFrom, requestId, finish](
                           bool safe, const QString &reason) {
            if (!safe) {
                if (requestId == m_diffRequestId)
                    m_diffError = reason;
                finish();
                return;
            }
            if (requestId != m_diffRequestId) {
                finish();
                return;
            }

            if (state == QStringLiteral("untracked")) {
                const QString vaultRel = pathToVault(validatedPath);
                const QString absolute = VaultUtils::resolveInsideRoot(m_vaultRoot, vaultRel, false);
                if (absolute.isEmpty()) {
                    m_diffError = QStringLiteral("Path is outside the vault.");
                    finish();
                    return;
                }
                const FileIO::ReadResult read = FileIO::readFile(
                    absolute, MaxDiffBytes + 1, m_vaultRoot);
                if (read.status != FileIO::ReadStatus::Ok) {
                    if (QFileInfo(absolute).size() > MaxDiffBytes)
                        m_diffTooLarge = true;
                    else
                        m_diffError = read.error;
                    finish();
                    return;
                }
                if (read.bytes.size() > MaxDiffBytes) {
                    m_diffTooLarge = true;
                    finish();
                    return;
                }
                const QByteArray &data = read.bytes;
                if (data.contains('\0')) {
                    m_diffBinary = true;
                    finish();
                    return;
                }
                QString text = QString::fromUtf8(data);
                if (text.endsWith(QLatin1Char('\n')))
                    text.chop(1);
                if (text.isEmpty()) {
                    m_diffText = QStringLiteral("+");
                } else {
                    QStringList lines = text.split(QLatin1Char('\n'));
                    for (QString &line : lines) {
                        if (line.endsWith(QLatin1Char('\r')))
                            line.chop(1);
                        line.prepend(QLatin1Char('+'));
                    }
                    m_diffText = lines.join(QLatin1Char('\n'));
                }
                finish();
                return;
            }

            QStringList args;
            args << QStringLiteral("diff") << QStringLiteral("--no-color")
                 << QStringLiteral("--no-ext-diff") << QStringLiteral("--no-textconv");
            if (state == QStringLiteral("staged"))
                args << QStringLiteral("--cached");
            if (state == QStringLiteral("conflict"))
                args << QStringLiteral("--cc");
            args << QStringLiteral("--") << validatedPath;
            if (!validatedFrom.isEmpty())
                args << validatedFrom;

            runProcess(args, MaxDiffBytes, [this, requestId, finish](const ProcessResult &result) {
                if (requestId == m_diffRequestId) {
                    if (result.truncated) {
                        m_diffTooLarge = true;
                    } else if (result.failedToStart) {
                        m_diffError = QStringLiteral("git");
                    } else if (result.exitCode != 0) {
                        m_diffError = summarizeError(result.err);
                    } else if (result.out.contains('\0')
                               || result.out.contains("Binary files ")) {
                        m_diffBinary = true;
                    } else {
                        m_diffText = QString::fromUtf8(result.out);
                    }
                }
                finish();
            }, m_repoRoot);
        });
    }, false);
}

void GitService::stage(const QString &path)
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    if (path.isEmpty())
        return;
    QString validatedPath;
    if (!findCurrentChange(path, QString(), QString(), &validatedPath)) {
        emit errorOccurred(QStringLiteral("error.git.path_not_in_status"));
        return;
    }
    enqueueUserJob([this, validatedPath] {
        runSafetyCheck([this, validatedPath](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runProcess({QStringLiteral("add"), QStringLiteral("-A"), QStringLiteral("--"),
                        validatedPath},
                       131072,
                       [this](const ProcessResult &result) {
                           if (result.failedToStart || result.exitCode != 0) {
                               reportProcessError(QStringLiteral("error.git.stage_failed"), result);
                               finishJob();
                               return;
                           }
                           runStatusCommand([this] { finishJob(); });
                       },
                       m_repoRoot);
        });
    });
}

void GitService::unstage(const QString &path, const QString &fromPath)
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    if (path.isEmpty())
        return;
    QString validatedPath;
    QString validatedFrom;
    if (!findCurrentChange(path, QStringLiteral("staged"), fromPath,
                           &validatedPath, &validatedFrom)) {
        emit errorOccurred(QStringLiteral("error.git.path_not_in_status"));
        return;
    }
    enqueueUserJob([this, validatedPath, validatedFrom] {
        runSafetyCheck([this, validatedPath, validatedFrom](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            QStringList args;
            args << QStringLiteral("reset") << QStringLiteral("-q") << QStringLiteral("--")
                 << validatedPath;
            if (!validatedFrom.isEmpty())
                args << validatedFrom;
            runProcess(args, 131072, [this](const ProcessResult &result) {
                if (result.failedToStart || result.exitCode != 0) {
                    reportProcessError(QStringLiteral("error.git.unstage_failed"), result);
                    finishJob();
                    return;
                }
                runStatusCommand([this] { finishJob(); });
            }, m_repoRoot);
        });
    });
}

void GitService::stageAll()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runSafetyCheck([this](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runStatusQuery([this](const StatusInfo &status) {
                applyStatus(status);
                if (status.conflicts > 0) {
                    emit errorOccurred(QStringLiteral("error.git.resolve_conflicts_first"));
                    finishJob();
                    return;
                }
                QStringList args;
                args << QStringLiteral("add") << QStringLiteral("-A");
                if (!m_vaultPrefix.isEmpty())
                    args << QStringLiteral("--") << m_vaultPrefix;
                runProcess(args, 131072,
                           [this](const ProcessResult &result) {
                               if (result.failedToStart || result.exitCode != 0) {
                                   reportProcessError(QStringLiteral("error.git.stage_failed"), result);
                                   finishJob();
                                   return;
                               }
                               runStatusCommand([this] { finishJob(); });
                           },
                           m_repoRoot);
            });
        });
    });
}

void GitService::unstageAll()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runSafetyCheck([this](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            QStringList args;
            args << QStringLiteral("reset") << QStringLiteral("-q");
            if (!m_vaultPrefix.isEmpty())
                args << QStringLiteral("--") << m_vaultPrefix;
            runProcess(args, 131072,
                       [this](const ProcessResult &result) {
                           if (result.failedToStart || result.exitCode != 0) {
                               reportProcessError(QStringLiteral("error.git.unstage_failed"), result);
                               finishJob();
                               return;
                           }
                           runStatusCommand([this] { finishJob(); });
                       },
                       m_repoRoot);
        });
    });
}

void GitService::commit(const QString &message)
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    if (message.trimmed().isEmpty()) {
        emit errorOccurred(QStringLiteral("error.git.empty_message"));
        return;
    }
    const QString commitMessage = message;
    enqueueUserJob([this, commitMessage] {
        runSafetyCheck([this, commitMessage](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runStatusQuery([this, commitMessage](const StatusInfo &status) {
                applyStatus(status);
                if (status.conflicts > 0) {
                    emit errorOccurred(QStringLiteral("error.git.unresolved_conflicts"));
                    finishJob();
                    return;
                }

                auto checkScopeThenCommit = [this, commitMessage] {
                    if (m_vaultPrefix.isEmpty()) {
                        auto doCommit = [this, commitMessage] {
                            runProcess({QStringLiteral("commit"), QStringLiteral("--no-verify"),
                                        QStringLiteral("-m"), commitMessage},
                                       0,
                                       [this](const ProcessResult &result) {
                                           runStatusCommand([this, result] {
                                               if (result.failedToStart || result.exitCode != 0) {
                                                   reportProcessError(
                                                       QStringLiteral("error.git.commit_failed"),
                                                       result);
                                               }
                                               finishJob();
                                           });
                                       },
                                       m_repoRoot);
                        };
                        doCommit();
                        return;
                    }
                    runProcess({QStringLiteral("diff"), QStringLiteral("--cached"),
                                QStringLiteral("--name-only"), QStringLiteral("--no-renames"),
                                QStringLiteral("-z")},
                               MaxStatusBytes,
                               [this, commitMessage](const ProcessResult &cachedResult) {
                                   if (cachedResult.failedToStart || cachedResult.exitCode != 0
                                       || cachedResult.truncated) {
                                       reportProcessError(QStringLiteral("error.git.commit_failed"),
                                                          cachedResult);
                                       finishJob();
                                       return;
                                   }
                                   const QList<QByteArray> paths = cachedResult.out.split('\0');
                                   for (const QByteArray &raw : paths) {
                                       if (raw.isEmpty())
                                           continue;
                                       const QString repoPath = decodePath(raw);
                                       if (!isInVaultScope(repoPath)) {
                                           emit errorOccurred(
                                               QStringLiteral("error.git.staged_outside_vault"));
                                           finishJob();
                                           return;
                                       }
                                   }
                                   runProcess({QStringLiteral("commit"), QStringLiteral("--no-verify"),
                                               QStringLiteral("-m"), commitMessage},
                                              0,
                                              [this](const ProcessResult &result) {
                                                  runStatusCommand([this, result] {
                                                      if (result.failedToStart
                                                          || result.exitCode != 0) {
                                                          reportProcessError(
                                                              QStringLiteral("error.git.commit_failed"),
                                                              result);
                                                      }
                                                      finishJob();
                                                  });
                                              },
                                              m_repoRoot);
                               },
                               m_repoRoot);
                };

                auto doCommit = [checkScopeThenCommit] { checkScopeThenCommit(); };

                if (status.staged > 0) {
                    doCommit();
                    return;
                }
                if (status.changes.isEmpty()) {
                    emit errorOccurred(QStringLiteral("error.git.nothing_to_commit"));
                    finishJob();
                    return;
                }
                QStringList addArgs;
                addArgs << QStringLiteral("add") << QStringLiteral("-A");
                if (!m_vaultPrefix.isEmpty())
                    addArgs << QStringLiteral("--") << m_vaultPrefix;
                runProcess(addArgs, 131072,
                           [this, doCommit](const ProcessResult &addResult) {
                               if (addResult.failedToStart || addResult.exitCode != 0) {
                                   reportProcessError(QStringLiteral("error.git.stage_failed"),
                                                      addResult);
                                   finishJob();
                                   return;
                               }
                               doCommit();
                           },
                           m_repoRoot);
            });
        });
    });
}

void GitService::pull()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runSafetyCheck([this](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runProcess({QStringLiteral("rev-parse"), QStringLiteral("--abbrev-ref"),
                        QStringLiteral("--symbolic-full-name"), QStringLiteral("@{u}")},
                       4096,
                       [this](const ProcessResult &upstream) {
                           if (upstream.failedToStart) {
                               reportProcessError(QStringLiteral("error.git.not_installed"), upstream);
                               finishJob();
                               return;
                           }
                           if (upstream.exitCode != 0) {
                               emit errorOccurred(QStringLiteral("error.git.no_upstream"));
                               finishJob();
                               return;
                           }
                           runProcess({QStringLiteral("pull"), QStringLiteral("--no-rebase"),
                                       QStringLiteral("--no-edit"), QStringLiteral("--quiet")},
                                      0,
                                      [this](const ProcessResult &result) {
                                          runStatusCommand([this, result] {
                                              const bool conflicted = m_conflictedCount > 0
                                                                      || m_mergeInProgress;
                                              if (conflicted) {
                                                  emit worktreeChanged();
                                                  emit mergeConflictDetected();
                                                  if (result.failedToStart || result.exitCode != 0)
                                                      emit errorOccurred(QStringLiteral("error.git.merge_conflict"));
                                              } else if (result.failedToStart || result.exitCode != 0) {
                                                  reportProcessError(QStringLiteral("error.git.pull_failed"),
                                                                     result);
                                              } else {
                                                  emit worktreeChanged();
                                              }
                                              finishJob();
                                          });
                                      },
                                      m_repoRoot);
                       },
                       m_repoRoot);
        });
    });
}

void GitService::runPushCommand(const QString &branch, bool setUpstream, std::function<void()> done)
{
    QStringList args;
    args << QStringLiteral("push") << QStringLiteral("--quiet");
    if (setUpstream)
        args << QStringLiteral("-u") << QStringLiteral("origin") << branch;
    runProcess(args, 0, [this, done](const ProcessResult &result) {
        runStatusCommand([this, done, result] {
            if (result.failedToStart || result.exitCode != 0) {
                reportProcessError(QStringLiteral("error.git.push_failed"), result);
            }
            done();
        });
    }, m_repoRoot);
}

void GitService::push()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runSafetyCheck([this](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runProcess({QStringLiteral("symbolic-ref"), QStringLiteral("--short"),
                        QStringLiteral("-q"), QStringLiteral("HEAD")},
                       4096,
                       [this](const ProcessResult &branchResult) {
                           if (branchResult.failedToStart) {
                               reportProcessError(QStringLiteral("error.git.not_installed"), branchResult);
                               finishJob();
                               return;
                           }
                           const QString branch = QString::fromUtf8(branchResult.out).trimmed();
                           if (branchResult.exitCode != 0 || branch.isEmpty()) {
                               emit errorOccurred(QStringLiteral("error.git.no_branch"));
                               finishJob();
                               return;
                           }
                           runProcess({QStringLiteral("rev-parse"), QStringLiteral("--abbrev-ref"),
                                       QStringLiteral("--symbolic-full-name"), QStringLiteral("@{u}")},
                                      4096,
                                      [this, branch](const ProcessResult &upstream) {
                                          if (upstream.failedToStart) {
                                              reportProcessError(
                                                  QStringLiteral("error.git.not_installed"), upstream);
                                              finishJob();
                                              return;
                                          }
                                          if (upstream.exitCode == 0) {
                                              runPushCommand(branch, false, [this] { finishJob(); });
                                              return;
                                          }
                                          runProcess({QStringLiteral("remote"),
                                                      QStringLiteral("get-url"),
                                                      QStringLiteral("origin")},
                                                     4096,
                                                     [this, branch](const ProcessResult &remote) {
                                                         if (!remote.failedToStart
                                                             && remote.exitCode == 0) {
                                                             emit pushUpstreamRequested(branch);
                                                         } else {
                                                             emit errorOccurred(
                                                                 QStringLiteral("error.git.no_upstream_push"),
                                                                 branch);
                                                         }
                                                         finishJob();
                                                     },
                                                     m_repoRoot);
                                      },
                                      m_repoRoot);
                       },
                       m_repoRoot);
        });
    });
}

void GitService::pushUpstream(const QString &branch)
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    const QString clean = branch.trimmed();
    if (clean.isEmpty() || clean.startsWith(QLatin1Char('-'))) {
        emit errorOccurred(QStringLiteral("error.git.no_branch"));
        return;
    }
    enqueueUserJob([this, clean] {
        runSafetyCheck([this, clean](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runProcess({QStringLiteral("check-ref-format"), QStringLiteral("--branch"), clean},
                       4096,
                       [this, clean](const ProcessResult &check) {
                           if (check.failedToStart) {
                               reportProcessError(QStringLiteral("error.git.not_installed"), check);
                               finishJob();
                               return;
                           }
                           if (check.exitCode != 0) {
                               emit errorOccurred(QStringLiteral("error.git.no_branch"));
                               finishJob();
                               return;
                           }
                           runPushCommand(clean, true, [this] { finishJob(); });
                       },
                       m_repoRoot);
        });
    });
}

void GitService::abortMerge()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runSafetyCheck([this](bool safe, const QString &reason) {
            if (!safe) {
                emit errorOccurred(QStringLiteral("error.git.unsafe_config"), reason);
                finishJob();
                return;
            }
            runProcess({QStringLiteral("merge"), QStringLiteral("--abort")}, 131072,
                       [this](const ProcessResult &result) {
                           if (result.failedToStart || result.exitCode != 0) {
                               reportProcessError(QStringLiteral("error.git.abort_merge_failed"), result);
                               finishJob();
                               return;
                           }
                           runStatusCommand([this] {
                               emit worktreeChanged();
                               finishJob();
                           });
                       },
                       m_repoRoot);
        });
    });
}

void GitService::onAskpassConnection()
{
    while (QLocalSocket *socket = m_askpassServer.nextPendingConnection()) {
        if (m_askpassSockets.size() >= MaxAskpassConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setParent(this);
        socket->setReadBufferSize(MaxAskpassBufferBytes);
        m_askpassSockets.append(socket);
        m_askpassBuffers.insert(socket, QByteArray());
        connect(socket, &QLocalSocket::readyRead, this,
                [this, socket] { readAskpassSocket(socket); });
        connect(socket, &QLocalSocket::disconnected, this,
                [this, socket] { onAskpassDisconnected(socket); });
    }
}

void GitService::readAskpassSocket(QLocalSocket *socket)
{
    if (!m_askpassBuffers.contains(socket))
        return;
    QByteArray buffer = m_askpassBuffers.value(socket) + socket->readAll();
    if (buffer.size() > MaxAskpassBufferBytes) {
        m_askpassBuffers.remove(socket);
        socket->abort();
        return;
    }
    const int tokenLine = buffer.indexOf('\n');
    if (tokenLine < 0) {
        m_askpassBuffers.insert(socket, buffer);
        return;
    }
    const QByteArray token = buffer.left(tokenLine);
    if (!constantTimeEquals(token, m_askpassToken)) {
        m_askpassBuffers.remove(socket);
        socket->abort();
        return;
    }
    const int lengthStart = tokenLine + 1;
    const int lengthLine = buffer.indexOf('\n', lengthStart);
    if (lengthLine < 0) {
        m_askpassBuffers.insert(socket, buffer);
        return;
    }
    bool ok = false;
    const int promptLength = buffer.mid(lengthStart, lengthLine - lengthStart).toInt(&ok);
    if (!ok || promptLength < 0 || promptLength > 64 * 1024) {
        m_askpassBuffers.remove(socket);
        socket->abort();
        return;
    }
    const int promptStart = lengthLine + 1;
    if (buffer.size() < promptStart + promptLength) {
        m_askpassBuffers.insert(socket, buffer);
        return;
    }
    const QString prompt = QString::fromUtf8(buffer.mid(promptStart, promptLength));
    m_askpassBuffers.remove(socket);

    AskpassRequest request;
    request.socket = socket;
    request.prompt = prompt;
    request.yesNo = askpassPromptIsYesNo(prompt);
    request.password = !request.yesNo && askpassPromptIsPassword(prompt);
    m_askpassQueue.enqueue(request);
    maybeShowAskpass();
}

void GitService::onAskpassDisconnected(QLocalSocket *socket)
{
    m_askpassSockets.removeAll(socket);
    m_askpassBuffers.remove(socket);
    QQueue<AskpassRequest> remaining;
    while (!m_askpassQueue.isEmpty()) {
        const AskpassRequest request = m_askpassQueue.dequeue();
        if (request.socket != socket)
            remaining.enqueue(request);
    }
    m_askpassQueue = remaining;
    if (m_askpassActive == socket) {
        m_askpassTimeout.stop();
        m_askpassActive = nullptr;
        m_askpassPrompt.clear();
        m_askpassPassword = false;
        m_askpassYesNo = false;
        m_askpassVisible = false;
        emit askpassChanged();
        maybeShowAskpass();
    }
    socket->deleteLater();
}

void GitService::maybeShowAskpass()
{
    if (m_askpassActive)
        return;
    while (!m_askpassQueue.isEmpty()) {
        const AskpassRequest request = m_askpassQueue.dequeue();
        if (!request.socket || request.socket->state() != QLocalSocket::ConnectedState)
            continue;
        m_askpassActive = request.socket;
        m_askpassPrompt = request.prompt;
        m_askpassPassword = request.password;
        m_askpassYesNo = request.yesNo;
        m_askpassVisible = true;
        m_askpassTimeout.start();
        emit askpassChanged();
        return;
    }
    m_askpassTimeout.stop();
    if (m_askpassVisible) {
        m_askpassVisible = false;
        m_askpassPrompt.clear();
        m_askpassPassword = false;
        m_askpassYesNo = false;
        emit askpassChanged();
    }
}

void GitService::answerAskpass(const QString &answer)
{
    if (!m_askpassActive)
        return;
    QLocalSocket *socket = m_askpassActive;
    m_askpassActive = nullptr;
    m_askpassTimeout.stop();
    const QByteArray bytes = answer.toUtf8();
    const QByteArray response = QByteArray::number(bytes.size()) + '\n' + bytes;
    socket->write(response);
    socket->flush();
    socket->disconnectFromServer();

    m_askpassPrompt.clear();
    m_askpassPassword = false;
    m_askpassYesNo = false;
    m_askpassVisible = false;
    emit askpassChanged();
    maybeShowAskpass();
}

void GitService::cancelAskpass()
{
    m_askpassTimeout.stop();
    if (m_askpassActive) {
        QLocalSocket *socket = m_askpassActive;
        m_askpassActive = nullptr;
        if (socket) {
            socket->abort();
        }
    }
    while (!m_askpassQueue.isEmpty()) {
        const AskpassRequest request = m_askpassQueue.dequeue();
        if (request.socket)
            request.socket->abort();
    }
    if (m_askpassVisible || !m_askpassPrompt.isEmpty()) {
        m_askpassVisible = false;
        m_askpassPrompt.clear();
        m_askpassPassword = false;
        m_askpassYesNo = false;
        emit askpassChanged();
    }
}

void GitService::closeAskpassSockets()
{
    m_askpassTimeout.stop();
    if (m_askpassActive) {
        m_askpassActive->abort();
        m_askpassActive = nullptr;
    }
    for (QLocalSocket *socket : m_askpassSockets) {
        if (!socket)
            continue;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    m_askpassSockets.clear();
    m_askpassBuffers.clear();
    m_askpassQueue.clear();
}

void GitService::onAskpassTimeout()
{
    cancelAskpass();
}

bool GitService::constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

bool GitService::askpassPromptIsYesNo(const QString &prompt)
{
    const QString lower = prompt.toLower();
    return lower.contains(QStringLiteral("are you sure you want to continue connecting"))
           || lower.contains(QStringLiteral("yes/no"));
}

bool GitService::askpassPromptIsPassword(const QString &prompt)
{
    const QString lower = prompt.toLower();
    return lower.contains(QStringLiteral("password")) || lower.contains(QStringLiteral("passphrase"));
}
