#pragma once

#include <QByteArray>
#include <QHash>
#include <QLocalServer>
#include <QObject>
#include <QPair>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <functional>

class QLocalSocket;

class GitService : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool repository READ repository NOTIFY repositoryChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString branch READ branch NOTIFY statusChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY statusChanged)
    Q_PROPERTY(int changeCount READ changeCount NOTIFY statusChanged)
    Q_PROPERTY(int stagedCount READ stagedCount NOTIFY statusChanged)
    Q_PROPERTY(int unstagedCount READ unstagedCount NOTIFY statusChanged)
    Q_PROPERTY(int conflictedCount READ conflictedCount NOTIFY statusChanged)
    Q_PROPERTY(int ahead READ ahead NOTIFY statusChanged)
    Q_PROPERTY(int behind READ behind NOTIFY statusChanged)
    Q_PROPERTY(bool mergeInProgress READ mergeInProgress NOTIFY statusChanged)
    Q_PROPERTY(QVariantList changes READ changes NOTIFY statusChanged)
    Q_PROPERTY(QString diffPath READ diffPath NOTIFY diffChanged)
    Q_PROPERTY(QString diffState READ diffState NOTIFY diffChanged)
    Q_PROPERTY(QString diffText READ diffText NOTIFY diffChanged)
    Q_PROPERTY(bool diffLoading READ diffLoading NOTIFY diffChanged)
    Q_PROPERTY(bool diffBinary READ diffBinary NOTIFY diffChanged)
    Q_PROPERTY(bool diffTooLarge READ diffTooLarge NOTIFY diffChanged)
    Q_PROPERTY(QString diffError READ diffError NOTIFY diffChanged)
    Q_PROPERTY(bool askpassVisible READ askpassVisible NOTIFY askpassChanged)
    Q_PROPERTY(QString askpassPrompt READ askpassPrompt NOTIFY askpassChanged)
    Q_PROPERTY(bool askpassPassword READ askpassPassword NOTIFY askpassChanged)
    Q_PROPERTY(bool askpassYesNo READ askpassYesNo NOTIFY askpassChanged)

public:
    explicit GitService(QObject *parent = nullptr);
    ~GitService() override;

    bool repository() const { return m_repository; }
    bool busy() const { return m_busy; }
    QString branch() const { return m_branch; }
    bool dirty() const { return m_changeCount > 0; }
    int changeCount() const { return m_changeCount; }
    int stagedCount() const { return m_stagedCount; }
    int unstagedCount() const { return m_unstagedCount; }
    int conflictedCount() const { return m_conflictedCount; }
    int ahead() const { return m_ahead; }
    int behind() const { return m_behind; }
    bool mergeInProgress() const { return m_mergeInProgress; }
    QVariantList changes() const { return m_changes; }

    QString diffPath() const { return m_diffPath; }
    QString diffState() const { return m_diffState; }
    QString diffText() const { return m_diffText; }
    bool diffLoading() const { return m_diffLoading; }
    bool diffBinary() const { return m_diffBinary; }
    bool diffTooLarge() const { return m_diffTooLarge; }
    QString diffError() const { return m_diffError; }

    bool askpassVisible() const { return m_askpassVisible; }
    QString askpassPrompt() const { return m_askpassPrompt; }
    bool askpassPassword() const { return m_askpassPassword; }
    bool askpassYesNo() const { return m_askpassYesNo; }

    void setVaultRoot(const QString &rootPath);
    void notifyVaultChanged();

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadDiff(const QString &path, const QString &state,
                              const QString &fromPath = QString());
    Q_INVOKABLE void stage(const QString &path);
    Q_INVOKABLE void unstage(const QString &path, const QString &fromPath = QString());
    Q_INVOKABLE void stageAll();
    Q_INVOKABLE void unstageAll();
    Q_INVOKABLE void commit(const QString &message);
    Q_INVOKABLE void pull();
    Q_INVOKABLE void push();
    Q_INVOKABLE void pushUpstream(const QString &branch);
    Q_INVOKABLE void abortMerge();
    Q_INVOKABLE void answerAskpass(const QString &answer);
    Q_INVOKABLE void cancelAskpass();

signals:
    void repositoryChanged();
    void busyChanged();
    void statusChanged();
    void diffChanged();
    void askpassChanged();
    void errorOccurred(const QString &key, const QString &detail = QString());
    void pushUpstreamRequested(const QString &branch);
    void mergeConflictDetected();
    void worktreeChanged();

private:
    struct ProcessResult {
        int exitCode = -1;
        bool failedToStart = false;
        bool truncated = false;
        QByteArray out;
        QByteArray err;
        QString error;
    };

    struct ChangeEntry {
        QString path;
        QString fromPath;
        QString state;
        QString code;
        QString vaultPath;
        bool openable = false;
    };

    struct StatusInfo {
        QString branch;
        QVector<ChangeEntry> changes;
        int staged = 0;
        int unstaged = 0;
        int conflicts = 0;
        int ahead = 0;
        int behind = 0;
        bool merge = false;
    };

    struct QueuedJob {
        std::function<void()> run;
        bool user = false;
    };

    struct AskpassRequest {
        QLocalSocket *socket = nullptr;
        QString prompt;
        bool password = false;
        bool yesNo = false;
    };

    void resetForVault();
    void scheduleStatusRefresh(int delayMs);
    void enqueueStatusJob();
    void enqueueUserJob(std::function<void()> run);
    void enqueueJob(std::function<void()> run, bool user);
    void pumpQueue();
    void finishJob();
    void updateBusy();

    void runProcess(const QStringList &args, int maxBytes,
                    std::function<void(const ProcessResult &)> callback,
                    const QString &workingDir = QString());
    QProcessEnvironment processEnvironment() const;
    void completeProcess(int exitCode, bool normalExit, const QString &errorString);
    void appendProcessOutput(QProcess *process);
    void appendProcessError(QProcess *process);

    void runDetection(std::function<void()> done);
    void runStatusQuery(std::function<void(const StatusInfo &)> callback);
    void runStatusCommand(std::function<void()> done);
    StatusInfo parseStatus(const QByteArray &data) const;
    void applyStatus(const StatusInfo &status);
    void clearRepositoryState();
    void reportProcessError(const QString &key, const ProcessResult &result);
    QString summarizeError(const QByteArray &error) const;
    QString pathToVault(const QString &repoPath) const;
    bool isInVaultScope(const QString &repoPath) const;
    bool findCurrentChange(const QString &path, const QString &state,
                           const QString &fromPath = QString(),
                           QString *validatedPath = nullptr,
                           QString *validatedFromPath = nullptr) const;
    QString unsafeConfigReason(const QByteArray &configList) const;
    QString unsafeAttributeContent(const QByteArray &bytes, const QString &source) const;
    void runAttributesCheck(std::function<void(bool, const QString &)> callback);
    void runIndexAttributeCheck(const QString &repoRoot,
                                const QVector<QPair<QString, QString>> &items, int index,
                                std::function<void(bool, const QString &)> callback);
    void runSafetyCheck(std::function<void(bool, const QString &)> callback);
    void runPushCommand(const QString &branch, bool setUpstream, std::function<void()> done);

    void onAskpassConnection();
    void readAskpassSocket(QLocalSocket *socket);
    void onAskpassDisconnected(QLocalSocket *socket);
    void maybeShowAskpass();
    void closeAskpassSockets();
    void onAskpassTimeout();
    static bool askpassPromptIsYesNo(const QString &prompt);
    static bool askpassPromptIsPassword(const QString &prompt);
    static bool constantTimeEquals(const QByteArray &a, const QByteArray &b);

    QString m_vaultRoot;
    QString m_gitExecutable;
    QString m_repoRoot;
    QString m_gitDir;
    QString m_vaultPrefix;
    bool m_repository = false;
    bool m_mergeInProgress = false;
    QString m_branch;
    int m_changeCount = 0;
    int m_stagedCount = 0;
    int m_unstagedCount = 0;
    int m_conflictedCount = 0;
    int m_ahead = 0;
    int m_behind = 0;
    QVariantList m_changes;

    QQueue<QueuedJob> m_queue;
    QProcess *m_process = nullptr;
    std::function<void(const ProcessResult &)> m_processCallback;
    QByteArray m_processOut;
    QByteArray m_processErr;
    int m_processMaxBytes = 0;
    bool m_processTruncated = false;
    bool m_currentJobActive = false;
    bool m_currentJobUser = false;
    int m_pendingUserJobs = 0;
    bool m_busy = false;

    QTimer m_statusTimer;
    bool m_statusJobQueued = false;
    bool m_statusDirty = false;

    QString m_diffPath;
    QString m_diffState;
    QString m_diffText;
    bool m_diffLoading = false;
    bool m_diffBinary = false;
    bool m_diffTooLarge = false;
    QString m_diffError;
    quint64 m_diffRequestId = 0;

    QLocalServer m_askpassServer;
    QByteArray m_askpassToken;
    QList<QLocalSocket *> m_askpassSockets;
    QHash<QLocalSocket *, QByteArray> m_askpassBuffers;
    QQueue<AskpassRequest> m_askpassQueue;
    QLocalSocket *m_askpassActive = nullptr;
    QString m_askpassPrompt;
    bool m_askpassPassword = false;
    bool m_askpassYesNo = false;
    bool m_askpassVisible = false;
    QTimer m_askpassTimeout;
};
