#include "gitservice.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUuid>
#include <algorithm>

namespace {

constexpr int MaxDiffBytes = 256 * 1024;
constexpr int MaxStatusBytes = 8 * 1024 * 1024;
constexpr qint64 AskpassCacheMs = 60000;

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

    m_askpassToken = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    for (int attempt = 0; attempt < 4 && !m_askpassServer.isListening(); ++attempt) {
        const QString name = QStringLiteral("mnemora-askpass-%1-%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate64(), 8, 16);
        QLocalServer::removeServer(name);
        m_askpassServer.listen(name);
    }
    connect(&m_askpassServer, &QLocalServer::newConnection, this, &GitService::onAskpassConnection);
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
    const QString clean = rootPath.isEmpty()
                              ? QString()
                              : QDir::cleanPath(QFileInfo(rootPath).absoluteFilePath());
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
    clearAskpassCache();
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
        if (detect)
            runDetection(finishStatus);
        else
            runStatusCommand(finishStatus);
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
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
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
        QString self = env.value(QStringLiteral("MNEMORA_ASKPASS_PROGRAM"));
        if (self.isEmpty())
            self = QCoreApplication::applicationFilePath();
        if (env.value(QStringLiteral("GIT_ASKPASS")).isEmpty())
            env.insert(QStringLiteral("GIT_ASKPASS"), self);
        if (env.value(QStringLiteral("SSH_ASKPASS")).isEmpty()) {
            env.insert(QStringLiteral("SSH_ASKPASS"), self);
            env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
        }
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
    m_processOut.clear();
    m_processErr.clear();
    m_processTruncated = false;
    m_processMaxBytes = maxBytes;
    m_processCallback = std::move(callback);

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
    process->start(QStringLiteral("git"), args);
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
                   runStatusCommand(done);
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
        ChangeEntry entry;
        entry.path = path;
        entry.fromPath = fromPath;
        entry.state = state;
        entry.code = code;
        entry.vaultPath = pathToVault(path);
        if (!entry.vaultPath.isEmpty()) {
            const QFileInfo info(m_repoRoot + QLatin1Char('/') + path);
            entry.openable = info.exists() && info.isFile();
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

    if (!m_repository || path.isEmpty()) {
        m_diffLoading = false;
        emit diffChanged();
        return;
    }

    enqueueJob([this, path, state, fromPath, requestId] {
        auto finish = [this, requestId] {
            if (requestId == m_diffRequestId) {
                m_diffLoading = false;
                emit diffChanged();
            }
            finishJob();
        };

        if (state == QStringLiteral("untracked")) {
            if (requestId != m_diffRequestId) {
                finish();
                return;
            }
            const QString absolute = m_repoRoot + QLatin1Char('/') + path;
            QFile file(absolute);
            if (!file.open(QIODevice::ReadOnly)) {
                m_diffError = file.errorString();
                finish();
                return;
            }
            const qint64 size = file.size();
            if (size > MaxDiffBytes) {
                m_diffTooLarge = true;
                finish();
                return;
            }
            const QByteArray data = file.read(MaxDiffBytes + 1);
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
        args << QStringLiteral("--") << path;
        if (!fromPath.isEmpty())
            args << fromPath;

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
    enqueueUserJob([this, path] {
        runProcess({QStringLiteral("add"), QStringLiteral("-A"), QStringLiteral("--"), path},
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
}

void GitService::unstage(const QString &path, const QString &fromPath)
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    if (path.isEmpty())
        return;
    enqueueUserJob([this, path, fromPath] {
        QStringList args;
        args << QStringLiteral("reset") << QStringLiteral("-q") << QStringLiteral("--") << path;
        if (!fromPath.isEmpty())
            args << fromPath;
        runProcess(args, 131072, [this](const ProcessResult &result) {
            if (result.failedToStart || result.exitCode != 0) {
                reportProcessError(QStringLiteral("error.git.unstage_failed"), result);
                finishJob();
                return;
            }
            runStatusCommand([this] { finishJob(); });
        }, m_repoRoot);
    });
}

void GitService::stageAll()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runStatusQuery([this](const StatusInfo &status) {
            applyStatus(status);
            if (status.conflicts > 0) {
                emit errorOccurred(QStringLiteral("error.git.resolve_conflicts_first"));
                finishJob();
                return;
            }
            runProcess({QStringLiteral("add"), QStringLiteral("-A")}, 131072,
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

void GitService::unstageAll()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
        runProcess({QStringLiteral("reset"), QStringLiteral("-q")}, 131072,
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
        runStatusQuery([this, commitMessage](const StatusInfo &status) {
            applyStatus(status);
            if (status.conflicts > 0) {
                emit errorOccurred(QStringLiteral("error.git.unresolved_conflicts"));
                finishJob();
                return;
            }

            auto doCommit = [this, commitMessage] {
                runProcess({QStringLiteral("commit"), QStringLiteral("-m"), commitMessage},
                           0,
                           [this](const ProcessResult &result) {
                               runStatusCommand([this, result] {
                                   if (result.failedToStart || result.exitCode != 0) {
                                       clearAskpassCache();
                                       reportProcessError(QStringLiteral("error.git.commit_failed"),
                                                          result);
                                   }
                                   finishJob();
                               });
                           },
                           m_repoRoot);
            };

            if (status.staged > 0) {
                doCommit();
                return;
            }
            if (status.changes.isEmpty()) {
                emit errorOccurred(QStringLiteral("error.git.nothing_to_commit"));
                finishJob();
                return;
            }
            runProcess({QStringLiteral("add"), QStringLiteral("-A")}, 131072,
                       [this, doCommit](const ProcessResult &addResult) {
                           if (addResult.failedToStart || addResult.exitCode != 0) {
                               reportProcessError(QStringLiteral("error.git.stage_failed"), addResult);
                               finishJob();
                               return;
                           }
                           doCommit();
                       },
                       m_repoRoot);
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
                                              clearAskpassCache();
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
                clearAskpassCache();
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
                                          reportProcessError(QStringLiteral("error.git.not_installed"),
                                                             upstream);
                                          finishJob();
                                          return;
                                      }
                                      if (upstream.exitCode == 0) {
                                          runPushCommand(branch, false, [this] { finishJob(); });
                                          return;
                                      }
                                      runProcess({QStringLiteral("remote"), QStringLiteral("get-url"),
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
        runPushCommand(clean, true, [this] { finishJob(); });
    });
}

void GitService::abortMerge()
{
    if (!m_repository) {
        emit errorOccurred(QStringLiteral("error.git.not_repo"));
        return;
    }
    enqueueUserJob([this] {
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
}

void GitService::onAskpassConnection()
{
    while (QLocalSocket *socket = m_askpassServer.nextPendingConnection()) {
        socket->setParent(this);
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
    const int tokenLine = buffer.indexOf('\n');
    if (tokenLine < 0) {
        m_askpassBuffers.insert(socket, buffer);
        return;
    }
    const QByteArray token = buffer.left(tokenLine);
    if (token != m_askpassToken) {
        m_askpassBuffers.remove(socket);
        socket->disconnectFromServer();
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
        socket->disconnectFromServer();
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
    request.cacheKey = prompt;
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
        m_askpassActive = nullptr;
        m_askpassActivePrompt.clear();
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
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (!m_askpassQueue.isEmpty()) {
        const AskpassRequest request = m_askpassQueue.dequeue();
        if (!request.socket || request.socket->state() != QLocalSocket::ConnectedState)
            continue;
        const auto cached = m_askpassCache.constFind(request.cacheKey);
        if (cached != m_askpassCache.constEnd()) {
            if (cached->expiresAt > now) {
                const QByteArray bytes = cached->answer.toUtf8();
                const QByteArray response = QByteArray::number(bytes.size()) + '\n' + bytes;
                request.socket->write(response);
                request.socket->flush();
                request.socket->disconnectFromServer();
                continue;
            }
            m_askpassCache.erase(cached);
        }
        m_askpassActive = request.socket;
        m_askpassActivePrompt = request.cacheKey;
        m_askpassPrompt = request.prompt;
        m_askpassPassword = request.password;
        m_askpassYesNo = request.yesNo;
        m_askpassVisible = true;
        emit askpassChanged();
        return;
    }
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
    const QString cacheKey = m_askpassActivePrompt;
    m_askpassActivePrompt.clear();
    if (!answer.isEmpty() && !cacheKey.isEmpty()) {
        m_askpassCache.insert(cacheKey,
                              AskpassCacheEntry{answer,
                                                QDateTime::currentMSecsSinceEpoch()
                                                    + AskpassCacheMs});
    }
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
    if (m_askpassActive) {
        QLocalSocket *socket = m_askpassActive;
        m_askpassActive = nullptr;
        m_askpassActivePrompt.clear();
        if (socket) {
            socket->abort();
        }
    }
    while (!m_askpassQueue.isEmpty()) {
        const AskpassRequest request = m_askpassQueue.dequeue();
        if (request.socket)
            request.socket->abort();
    }
    clearAskpassCache();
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
    if (m_askpassActive) {
        m_askpassActive->abort();
        m_askpassActive = nullptr;
    }
    m_askpassActivePrompt.clear();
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

void GitService::clearAskpassCache()
{
    m_askpassCache.clear();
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
