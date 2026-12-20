#pragma once

#include "markdownpreview.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <memory>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

struct NoteSearchCache;

class NoteIndex : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchResultsChanged)
    Q_PROPERTY(bool searchRunning READ searchRunning NOTIFY searchRunningChanged)

public:
    explicit NoteIndex(QObject *parent = nullptr);
    ~NoteIndex() override;

    void setVaultRoot(const QString &rootAbs);
    QString vaultRoot() const { return m_root; }
    void setShowHidden(bool showHidden);
    bool showHidden() const { return m_showHidden; }
    void notifyVaultChanged();
    void notifyContentChanged();

    int revision() const { return m_revision; }
    QVariantList searchResults() const { return m_searchResults; }
    bool searchRunning() const { return m_searchRunning; }

    enum class ImageResolutionStatus { Ok, NotFound, Ambiguous, Invalid, Unsupported };

    struct ImageResolution {
        ImageResolutionStatus status = ImageResolutionStatus::Invalid;
        QString relPath;
        QString errorKey;
    };

    // Plain C++ API.
    QString resolveWikiTarget(const QString &target, const QString &fromRelPath) const;
    ImageResolution resolveImageLink(MarkdownImageKind kind, const QString &target,
                                     const QString &fromRelPath) const;
    QStringList imageRels() const;
    bool preferMarkdownLinks() const;
    QString imageLinkForRel(const QString &imageRel, const QString &noteRel,
                            int width = 0, int height = 0,
                            const QString &alt = QString()) const;
    QString relativePathBetween(const QString &fromDirRel, const QString &toRel) const;
    int headingLine(const QString &relPath, const QString &heading) const;
    QString relativePath(const QString &absPath) const;
    QString absolutePath(const QString &relPath) const;
    bool rewriteLinksAfterMove(const QString &oldAbsPath, const QString &newAbsPath,
                               const QString &openAbsPath, bool openModified,
                               const QString &openBufferText, QString *updatedOpenText,
                               QStringList *errors);
    bool setIcon(const QString &relPath, const QString &iconName, bool isDir,
                 QString *error = nullptr);
    Q_INVOKABLE QString iconNameForPath(const QString &relPath, bool isDir) const;
    QString embedExcerptForTarget(const QString &target, const QString &fromAbsPath) const;
    Q_INVOKABLE QVariantMap renderTemplateResult(const QString &templateRel,
                                                const QString &title) const;
    QString renderTemplate(const QString &templateRel, const QString &title,
                           QString *error = nullptr) const;

    // QML API.
    Q_INVOKABLE QVariantList quickSwitchFiles(const QString &query) const;
    Q_INVOKABLE QVariantList wikiSuggestions(const QString &noteFragment,
                                             const QString &headingFragment,
                                             bool headingMode,
                                             const QString &currentAbsPath) const;
    Q_INVOKABLE QVariantList backlinksForPath(const QString &absPath) const;
    Q_INVOKABLE QVariantList tags() const;
    Q_INVOKABLE QVariantList tagMatches(const QString &tag) const;
    Q_INVOKABLE QVariantList templates() const;
    Q_INVOKABLE QVariantList availableIcons() const;
    Q_INVOKABLE void startSearch(const QString &query, bool caseSensitive);
    Q_INVOKABLE void cancelSearch();

signals:
    void changed();
    void searchResultsChanged();
    void searchRunningChanged();

private:
    struct SearchHit {
        QString relPath;
        QString name;
        int line = 0;
        QString before;
        QString match;
        QString after;
    };

    struct SearchState {
        QVector<SearchHit> hits;
        int generation = 0;
    };

    void emitChanged();
    void clearSearchState();
    void scheduleSearchStart();
    void startSearchTask();
    void applySearchResult(int generation, const QVector<SearchHit> &hits);

    QStringList noteRels() const;
    void ensureImageIndex() const;
    QVector<QString> allTextFiles() const;
    void collectFiles(const QString &relDir, bool notesOnly, QVector<QString> *out) const;
    void collectImageFiles(const QString &relDir, QVector<QString> *out) const;
    bool pathExistsInsideRoot(const QString &absPath) const;

    QString m_root;
    bool m_showHidden = false;
    int m_revision = 0;

    mutable bool m_noteRelsCached = false;
    mutable QStringList m_noteRels;
    mutable bool m_filesCached = false;
    mutable QVector<QString> m_files;

    mutable bool m_imageRelsCached = false;
    mutable QStringList m_imageRels;
    mutable QSet<QString> m_imageSet;
    mutable QHash<QString, QStringList> m_imagesByName;
    mutable bool m_preferMarkdownCached = false;
    mutable bool m_preferMarkdownLinks = false;

    mutable bool m_folderIconsCached = false;
    mutable qint64 m_folderIconsMtime = -1;
    mutable QHash<QString, QString> m_folderIcons;
    struct NoteIconCache {
        qint64 mtimeNs = -1;
        QString icon;
    };
    mutable QHash<QString, NoteIconCache> m_noteIcons;

    QTimer m_searchTimer;
    int m_searchGeneration = 0;
    QString m_searchQuery;
    bool m_searchCaseSensitive = false;
    bool m_searchRunning = false;
    bool m_searchTaskRunning = false;
    bool m_searchPending = false;
    QVariantList m_searchResults;
    std::shared_ptr<NoteSearchCache> m_searchCache;
};
