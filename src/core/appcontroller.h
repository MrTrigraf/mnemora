#pragma once

#include "filebrowser.h"
#include "gitservice.h"
#include "noteindex.h"
#include "searchcontroller.h"
#include "textdocument.h"
#include "vaultcontroller.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <optional>

class Settings;

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList recentFolders READ recentFolders NOTIFY recentFoldersChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedPath READ selectedPath NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedKind READ selectedKind NOTIFY selectionChanged)
    Q_PROPERTY(QString errorKey READ errorKey NOTIFY errorKeyChanged)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY errorKeyChanged)
    Q_PROPERTY(TextDocument *document READ document NOTIFY documentChanged)
    Q_PROPERTY(VaultController *vault READ vault CONSTANT)
    Q_PROPERTY(NoteIndex *notes READ notes CONSTANT)
    Q_PROPERTY(GitService *git READ git CONSTANT)
    Q_PROPERTY(FileBrowser *picker READ picker CONSTANT)
    Q_PROPERTY(bool vaultOpen READ vaultOpen NOTIFY selectionChanged)
    Q_PROPERTY(bool pendingVaultOpen READ pendingVaultOpen NOTIFY pendingVaultOpenChanged)
    Q_PROPERTY(bool editorOpen READ editorOpen NOTIFY editorChanged)
    Q_PROPERTY(bool editorModified READ editorModified NOTIFY editorStateChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY editorStateChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY editorStateChanged)
    Q_PROPERTY(QString encodingLabel READ encodingLabel NOTIFY editorStateChanged)
    Q_PROPERTY(QString lineEndingLabel READ lineEndingLabel NOTIFY editorStateChanged)
    Q_PROPERTY(bool mixedLineEndings READ mixedLineEndings NOTIFY editorStateChanged)
    Q_PROPERTY(int externalState READ externalState NOTIFY editorStateChanged)
    Q_PROPERTY(QString languageId READ languageId NOTIFY documentFactsChanged)
    Q_PROPERTY(bool highlightingEnabled READ highlightingEnabled NOTIFY documentFactsChanged)
    Q_PROPERTY(bool largeFileHighlighting READ largeFileHighlighting NOTIFY documentFactsChanged)
    Q_PROPERTY(bool markdownPreviewAvailable READ markdownPreviewAvailable NOTIFY documentFactsChanged)
    Q_PROPERTY(bool markdownPreview READ markdownPreview NOTIFY previewModeChanged)
    Q_PROPERTY(qint64 fileSizeBytes READ fileSizeBytes NOTIFY documentFactsChanged)
    Q_PROPERTY(SearchController *search READ search CONSTANT)
    Q_PROPERTY(bool encodingChoiceVisible READ encodingChoiceVisible NOTIFY encodingChoiceChanged)
    Q_PROPERTY(QVariantList encodingChoices READ encodingChoices NOTIFY encodingChoiceChanged)

public:
    enum SaveFlag {
        SaveAllowInPlace = 1,
        SaveForceOverwrite = 2,
        SaveNormalizeMixed = 4
    };
    Q_ENUM(SaveFlag)

    explicit AppController(Settings *settings, QObject *parent = nullptr);

    QStringList recentFolders() const;
    bool hasSelection() const { return !m_selectedKind.isEmpty(); }
    QString selectedPath() const { return m_selectedPath; }
    QString selectedKind() const { return m_selectedKind; }
    QString errorKey() const { return m_errorKey; }
    QString errorDetail() const { return m_errorDetail; }

    TextDocument *document() const { return m_document; }
    VaultController *vault() const { return m_vault; }
    NoteIndex *notes() const { return m_notes; }
    GitService *git() const { return m_git; }
    FileBrowser *picker() const { return m_picker; }
    bool vaultOpen() const { return m_selectedKind == QStringLiteral("folder") && m_vault && m_vault->isOpen(); }
    bool pendingVaultOpen() const { return !m_pendingOpenPath.isEmpty(); }
    bool editorOpen() const
    {
        return m_document && !m_document->filePath().isEmpty()
               && (m_selectedKind == QStringLiteral("file") || m_selectedKind == QStringLiteral("folder"));
    }
    bool editorModified() const { return m_document && m_document->isModified(); }
    bool canUndo() const { return m_document && m_document->canUndo(); }
    bool canRedo() const { return m_document && m_document->canRedo(); }
    QString encodingLabel() const { return m_document ? m_document->encodingName() : QString(); }
    QString lineEndingLabel() const { return m_document ? m_document->lineEndingName() : QString(); }
    bool mixedLineEndings() const { return m_document && m_document->hasMixedLineEndings(); }
    int externalState() const { return m_document ? m_document->externalState() : 0; }
    QString languageId() const { return m_languageId; }
    bool highlightingEnabled() const { return m_highlightingEnabled; }
    bool largeFileHighlighting() const { return m_largeFileHighlighting; }
    bool markdownPreviewAvailable() const
    {
        return m_document && !m_document->filePath().isEmpty()
               && m_languageId == QStringLiteral("markdown")
               && !m_document->isLargeFileMode();
    }
    bool markdownPreview() const { return m_markdownPreview && markdownPreviewAvailable(); }
    qint64 fileSizeBytes() const { return m_fileSizeBytes; }
    SearchController *search() const { return m_search; }
    bool encodingChoiceVisible() const { return !m_pendingEncodingPath.isEmpty(); }
    QVariantList encodingChoices() const;

    Q_INVOKABLE void selectFile(const QString &pathOrUrl);
    Q_INVOKABLE void selectFolder(const QString &pathOrUrl);
    Q_INVOKABLE void openRecentFolder(const QString &pathOrUrl);
    Q_INVOKABLE void selectClone();
    Q_INVOKABLE void removeRecentFolder(const QString &path);
    Q_INVOKABLE void goHome();

    Q_INVOKABLE int openVaultFile(const QString &relPath);
    Q_INVOKABLE int openVaultFileAtLine(const QString &relPath, int line);
    Q_INVOKABLE int openNoteLink(const QString &target);
    Q_INVOKABLE int openPendingVaultFile();
    Q_INVOKABLE int discardPendingVaultFile();
    Q_INVOKABLE void cancelPendingVaultOpen();
    Q_INVOKABLE void closeVaultFile();
    Q_INVOKABLE void toggleMarkdownPreview();
    Q_INVOKABLE void toggleLargeFileHighlighting();
    Q_INVOKABLE int setNoteIcon(const QString &relPath, const QString &iconName, bool isDir);
    Q_INVOKABLE int createFileFromTemplate(const QString &parentRel, const QString &name,
                                           const QString &templateRel);
    Q_INVOKABLE void reportError(const QString &key, const QString &detail = QString());

    Q_INVOKABLE void confirmEncoding(const QString &encodingId);
    Q_INVOKABLE void cancelEncodingChoice();
    Q_INVOKABLE int saveDocument(int flags = 0);
    Q_INVOKABLE bool reloadDocument();
    Q_INVOKABLE void undoDocument();
    Q_INVOKABLE void redoDocument();
    Q_INVOKABLE void clearError();

signals:
    void recentFoldersChanged();
    void selectionChanged();
    void errorKeyChanged();
    void documentChanged();
    void editorChanged();
    void editorStateChanged();
    void documentFactsChanged();
    void encodingChoiceChanged();
    void pendingVaultOpenChanged();
    void previewModeChanged();
    void revealLineRequested(int line);

private:
    static QString localPath(const QString &pathOrUrl);
    void setError(const QString &key, const QString &detail = QString());
    void clearErrorInternal();
    void setSelection(const QString &kind, const QString &path);
    int openFileWithEncoding(const QString &path,
                             std::optional<TextCodec::Encoding> forcedEncoding,
                             bool vaultMode);
    int openInVault(const QString &absPath);
    int openVaultFileInternal(const QString &relPath, int line, const QString &heading);
    void applyPendingReveal();
    void closeDocumentInternal();
    void buildEncodingChoices();
    void refreshDocumentFacts();

    Settings *m_settings = nullptr;
    TextDocument *m_document = nullptr;
    SearchController *m_search = nullptr;
    VaultController *m_vault = nullptr;
    NoteIndex *m_notes = nullptr;
    GitService *m_git = nullptr;
    FileBrowser *m_picker = nullptr;
    QString m_selectedKind;
    QString m_selectedPath;
    QString m_errorKey;
    QString m_errorDetail;
    QString m_languageId = QStringLiteral("plain");
    bool m_highlightingEnabled = false;
    bool m_largeFileHighlighting = false;
    bool m_markdownPreview = true;
    qint64 m_fileSizeBytes = 0;

    QString m_pendingOpenPath;
    QString m_pendingHeading;
    int m_pendingOpenLine = -1;
    QString m_pendingEncodingPath;
    TextCodec::Encoding m_suggestedEncoding = TextCodec::Encoding::Utf8;
    QVariantList m_encodingChoices;
};
