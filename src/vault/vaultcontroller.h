#pragma once

#include "vaulttreemodel.h"
#include "vaultutils.h"

#include <QByteArray>
#include <QCollator>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class VaultController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString rootPath READ rootPath NOTIFY rootChanged)
    Q_PROPERTY(QString rootName READ rootName NOTIFY rootChanged)
    Q_PROPERTY(bool open READ isOpen NOTIFY rootChanged)
    Q_PROPERTY(VaultTreeModel *tree READ tree CONSTANT)
    Q_PROPERTY(QString selectedRelPath READ selectedRelPath NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedName READ selectedName NOTIFY selectionChanged)
    Q_PROPERTY(bool selectedIsDir READ selectedIsDir NOTIFY selectionChanged)
    Q_PROPERTY(bool showHidden READ showHidden NOTIFY showHiddenChanged)
    Q_PROPERTY(bool hasClipboard READ hasClipboard NOTIFY clipboardChanged)
    Q_PROPERTY(bool clipboardIsCut READ clipboardIsCut NOTIFY clipboardChanged)
    Q_PROPERTY(bool clipboardHasImage READ clipboardHasImage NOTIFY clipboardChanged)
    Q_PROPERTY(bool conflictActive READ conflictActive NOTIFY conflictChanged)
    Q_PROPERTY(QString conflictName READ conflictName NOTIFY conflictChanged)
    Q_PROPERTY(QString conflictSuggestedName READ conflictSuggestedName NOTIFY conflictChanged)
    Q_PROPERTY(bool pendingDeleteActive READ pendingDeleteActive NOTIFY pendingDeleteChanged)
    Q_PROPERTY(QString pendingDeleteName READ pendingDeleteName NOTIFY pendingDeleteChanged)

public:
    explicit VaultController(QObject *parent = nullptr);

    bool open(const QString &path);
    void close();

    bool isOpen() const { return !m_rootPath.isEmpty(); }
    QString rootPath() const { return m_rootPath; }
    QString rootName() const;
    VaultTreeModel *tree() const { return m_tree; }
    QString selectedRelPath() const { return m_selectedRelPath; }
    QString selectedName() const;
    bool selectedIsDir() const;
    bool showHidden() const { return m_showHidden; }
    bool hasClipboard() const { return !m_clipboardRel.isEmpty(); }
    bool clipboardIsCut() const { return m_clipboardCut; }
    bool conflictActive() const { return m_conflict.kind != ConflictKind::None; }
    QString conflictName() const { return m_conflictName; }
    QString conflictSuggestedName() const { return m_conflictSuggestedName; }
    bool pendingDeleteActive() const { return !m_pendingDeleteRel.isEmpty(); }
    QString pendingDeleteName() const;

    Q_INVOKABLE QString absolutePath(const QString &relPath) const;
    Q_INVOKABLE QString relativePath(const QString &absPath) const;
    Q_INVOKABLE QString parentRel(const QString &relPath) const;
    Q_INVOKABLE QString targetDir() const;
    Q_INVOKABLE void selectItem(const QString &relPath);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void toggleDir(const QString &relPath);
    Q_INVOKABLE bool isExpanded(const QString &relPath) const;
    Q_INVOKABLE bool isDir(const QString &relPath) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void toggleHidden();
    Q_INVOKABLE bool nameTaken(const QString &destDirRel, const QString &name) const;
    Q_INVOKABLE QVariantList folderChoices(const QString &excludeRelPath) const;

    Q_INVOKABLE int createFile(const QString &parentRel, const QString &name);
    int createFileWithContent(const QString &parentRel, const QString &name,
                              const QByteArray &content);
    Q_INVOKABLE int createFolder(const QString &parentRel, const QString &name);
    Q_INVOKABLE int renameItem(const QString &relPath, const QString &newName);
    Q_INVOKABLE int duplicateItem(const QString &relPath);
    Q_INVOKABLE void copyItem(const QString &relPath);
    Q_INVOKABLE void cutItem(const QString &relPath);
    bool clipboardHasImage() const;
    Q_INVOKABLE int pasteInto(const QString &destDirRel);
    Q_INVOKABLE int moveItem(const QString &relPath, const QString &destDirRel);
    Q_INVOKABLE int importUrls(const QVariantList &urls, const QString &destDirRel);
    Q_INVOKABLE int saveImageBytes(const QString &destDirRel, const QString &suggestedName,
                                   const QByteArray &bytes, const QString &extension);
    int saveImageBytesToDir(const QString &destDirRel, const QString &suggestedName,
                            const QByteArray &bytes, const QString &extension,
                            QString *savedRel = nullptr);
    int saveImageFromAbsolute(const QString &absPath, const QString &destDirRel,
                              QString *savedRel = nullptr);
    int pasteImageFromClipboard(const QString &destDirRel, QString *savedRel = nullptr);
    Q_INVOKABLE int removeItem(const QString &relPath);
    Q_INVOKABLE int confirmPermanentDelete();
    Q_INVOKABLE void cancelDelete();
    Q_INVOKABLE int resolveConflict(int decision, const QString &newName = QString());

signals:
    void rootChanged();
    void selectionChanged();
    void showHiddenChanged();
    void clipboardChanged();
    void conflictChanged();
    void pendingDeleteChanged();
    void pathMoved(const QString &oldAbsPath, const QString &newAbsPath);
    void pathRemoved(const QString &absPath);
    void imageSaved(const QString &relPath, const QString &fileName);
    void refreshed();
    void contentRefreshed();
    void errorOccurred(const QString &key, const QString &detail = QString());

private:
    struct Node {
        QString relPath;
        QString name;
        bool isDir = false;
        bool symLink = false;
        bool loaded = false;
        bool expanded = false;
        QStringList children;
    };

    enum class ConflictKind { None, Paste, Move, Import };

    struct PendingConflict {
        ConflictKind kind = ConflictKind::None;
        QString sourceRel;
        bool cut = false;
        QString destDirRel;
        QStringList importPending;
    };

    bool reloadDirectory(const QString &relPath);
    void reloadRecursive(const QString &relPath);
    void eraseSubtree(const QString &relPath);
    void rebuildRows();
    void armWatchers();
    void refreshFromWatchers();
    Node *findNode(const QString &relPath);
    const Node *findNode(const QString &relPath) const;
    QString absForRel(const QString &relPath) const;
    bool resolveNoSymlink(const QString &relPath, bool allowMissing, QString *cleanOut = nullptr,
                          QString *absOut = nullptr) const;
    QString destDirAbs(const QString &destDirRel, bool *ok = nullptr) const;
    QString dirAbsForNewChild(const QString &parentRel, bool *ok = nullptr) const;
    bool insideRoot(const QString &canonicalPath) const;
    bool relItemExists(const QString &relPath) const;
    bool readChildren(const QString &relPath, QVector<VaultUtils::DirEntry> *entries) const;
    void combineRelAfterMove(const QString &oldRel, const QString &newRel);
    void clearClipboard();
    void clearConflict();
    void setConflict(const PendingConflict &pending, const QString &name);
    int executePending(PendingConflict pending, const QString &targetName, bool replaceFirst);
    int continueImport(PendingConflict pending, const QString &targetName, bool replaceFirst);
    void setError(const QString &key, const QString &detail = QString());
    void afterRemoved(const QString &absPath, const QString &relPath);
    void appendFolderChoices(const QString &dirRel, int depth, const QString &excludeRel,
                             QSet<QString> &ancestors, QVariantList &out) const;

    VaultTreeModel *m_tree = nullptr;
    QString m_rootPath;
    QHash<QString, Node> m_nodes;
    QString m_selectedRelPath;
    bool m_showHidden = false;
    QString m_clipboardRel;
    bool m_clipboardCut = false;
    PendingConflict m_conflict;
    QString m_conflictName;
    QString m_conflictSuggestedName;
    QString m_pendingDeleteRel;

    QFileSystemWatcher m_watcher;
    QTimer m_watchDebounce;
    QCollator m_collator;
    bool m_refreshing = false;
};
