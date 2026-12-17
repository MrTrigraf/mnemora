#include "appcontroller.h"
#include "language.h"
#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QVariantMap>

AppController::AppController(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_document(new TextDocument(this)),
      m_search(new SearchController(m_document, this)), m_vault(new VaultController(this))
{
    if (m_settings) {
        connect(m_settings, &Settings::recentFoldersChanged,
                this, &AppController::recentFoldersChanged);
    }

    connect(m_document, &TextDocument::modifiedChanged,
            this, &AppController::editorStateChanged);
    connect(m_document, &TextDocument::undoStateChanged,
            this, &AppController::editorStateChanged);
    connect(m_document, &TextDocument::metadataChanged, this, [this] {
        emit editorStateChanged();
        refreshDocumentFacts();
    });
    connect(m_document, &TextDocument::externalStateChanged,
            this, &AppController::editorStateChanged);
    connect(m_document, &TextDocument::documentReset, this, [this] {
        refreshDocumentFacts();
        emit documentChanged();
        emit editorStateChanged();
        emit editorChanged();
    });

    connect(m_vault, &VaultController::errorOccurred, this,
            [this](const QString &key, const QString &detail) { setError(key, detail); });
    connect(m_vault, &VaultController::pathMoved, this,
            [this](const QString &oldAbsPath, const QString &newAbsPath) {
                if (!m_document || m_document->filePath().isEmpty())
                    return;
                const QString current = QDir::cleanPath(
                    QFileInfo(m_document->filePath()).absoluteFilePath());
                const QString oldPath = QDir::cleanPath(
                    QFileInfo(oldAbsPath).absoluteFilePath());
                const QString newPath = QDir::cleanPath(
                    QFileInfo(newAbsPath).absoluteFilePath());
                QString target;
                if (current == oldPath) {
                    target = newPath;
                } else if (current.startsWith(oldPath + QLatin1Char('/'))) {
                    target = newPath + current.mid(oldPath.size());
                } else {
                    return;
                }
                m_document->retargetFile(target);
                if (m_selectedKind == QStringLiteral("file"))
                    setSelection(QStringLiteral("file"), target);
                refreshDocumentFacts();
                emit editorStateChanged();
            });
    connect(m_vault, &VaultController::pathRemoved, this,
            [this](const QString &absPath) {
                if (!m_document || m_document->filePath().isEmpty())
                    return;
                const QString current = QDir::cleanPath(
                    QFileInfo(m_document->filePath()).absoluteFilePath());
                const QString removed = QDir::cleanPath(QFileInfo(absPath).absoluteFilePath());
                if (current != removed && !current.startsWith(removed + QLatin1Char('/')))
                    return;
                if (!m_document->isModified()) {
                    closeDocumentInternal();
                } else {
                    m_document->refreshExternalState();
                    emit editorStateChanged();
                }
            });
}

void AppController::refreshDocumentFacts()
{
    QString languageId = QStringLiteral("plain");
    bool highlightingEnabled = false;
    qint64 fileSizeBytes = 0;

    if (m_document) {
        const QString path = m_document->filePath();
        if (!path.isEmpty()) {
            const QFileInfo info(path);
            if (info.exists() && info.isFile())
                fileSizeBytes = info.size();
        }
        const QString firstLine = m_document->lineCount() > 0 ? m_document->lineText(0)
                                                               : QString();
        const LanguageId language = LanguageRegistry::detect(path, firstLine);
        languageId = LanguageRegistry::name(language);
        highlightingEnabled = language != LanguageId::Plain && !m_document->isLargeFileMode();
    }

    if (m_languageId == languageId && m_highlightingEnabled == highlightingEnabled
        && m_fileSizeBytes == fileSizeBytes) {
        return;
    }
    m_languageId = languageId;
    m_highlightingEnabled = highlightingEnabled;
    m_fileSizeBytes = fileSizeBytes;
    emit documentFactsChanged();
    emit previewModeChanged();
}

QStringList AppController::recentFolders() const
{
    return m_settings ? m_settings->recentFolders() : QStringList{};
}

QVariantList AppController::encodingChoices() const
{
    return m_encodingChoices;
}

QString AppController::localPath(const QString &pathOrUrl)
{
    const QString input = pathOrUrl.trimmed();
    if (input.isEmpty())
        return {};

    const QUrl url(input);
    if (url.isLocalFile())
        return url.toLocalFile();
    return input;
}

void AppController::setError(const QString &key, const QString &detail)
{
    if (m_errorKey == key && m_errorDetail == detail)
        return;
    m_errorKey = key;
    m_errorDetail = detail;
    emit errorKeyChanged();
}

void AppController::clearErrorInternal()
{
    setError(QString(), QString());
}

void AppController::clearError()
{
    clearErrorInternal();
}

void AppController::setSelection(const QString &kind, const QString &path)
{
    const bool wasEditor = editorOpen();
    if (m_selectedKind == kind && m_selectedPath == path)
        return;
    m_selectedKind = kind;
    m_selectedPath = path;
    emit selectionChanged();
    if (wasEditor != editorOpen())
        emit editorChanged();
}

void AppController::closeDocumentInternal()
{
    if (!m_document || m_document->filePath().isEmpty())
        return;
    if (!m_pendingOpenPath.isEmpty()) {
        m_pendingOpenPath.clear();
        emit pendingVaultOpenChanged();
    }
    m_document->loadSynthetic(QString());
}

int AppController::openFileWithEncoding(const QString &path,
                                        std::optional<TextCodec::Encoding> forcedEncoding,
                                        bool vaultMode)
{
    const TextDocument::OpenOutcome outcome = m_document->openFile(path, forcedEncoding);
    switch (outcome.status) {
    case TextDocument::OpenStatus::Ok:
        m_pendingEncodingPath.clear();
        m_encodingChoices.clear();
        emit encodingChoiceChanged();
        clearErrorInternal();
        m_markdownPreview = true;
        emit previewModeChanged();
        if (vaultMode) {
            if (m_selectedKind != QStringLiteral("folder"))
                setSelection(QStringLiteral("folder"), m_vault->rootPath());
        } else {
            if (m_vault && m_vault->isOpen())
                m_vault->close();
            setSelection(QStringLiteral("file"), m_document->filePath());
        }
        emit editorStateChanged();
        return 0;
    case TextDocument::OpenStatus::EncodingChoiceRequired:
        m_pendingEncodingPath = QFileInfo(path).absoluteFilePath();
        m_suggestedEncoding = outcome.suggested;
        buildEncodingChoices();
        clearErrorInternal();
        emit encodingChoiceChanged();
        return 0;
    case TextDocument::OpenStatus::Binary:
        m_pendingEncodingPath.clear();
        emit encodingChoiceChanged();
        setError(QStringLiteral("error.binary_file"), outcome.error);
        return 2;
    case TextDocument::OpenStatus::DecodeError:
        m_pendingEncodingPath.clear();
        emit encodingChoiceChanged();
        setError(QStringLiteral("error.decode_failed"), outcome.error);
        return 2;
    case TextDocument::OpenStatus::NotFound:
        setError(QStringLiteral("error.file_not_found"), outcome.error);
        return 2;
    case TextDocument::OpenStatus::IoError:
        setError(QStringLiteral("error.open_failed"), outcome.error);
        return 2;
    }
    return 2;
}

void AppController::selectFile(const QString &pathOrUrl)
{
    const QString path = localPath(pathOrUrl);
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists() || !info.isFile()) {
        setError(QStringLiteral("error.file_not_found"));
        return;
    }
    openFileWithEncoding(info.absoluteFilePath(), std::nullopt, false);
}

int AppController::openInVault(const QString &absPath)
{
    if (!vaultOpen())
        return 2;
    return openFileWithEncoding(absPath, std::nullopt, true);
}

int AppController::openVaultFile(const QString &relPath)
{
    if (!vaultOpen() || !m_vault)
        return 2;
    const QString abs = m_vault->absolutePath(relPath);
    if (abs.isEmpty()) {
        setError(QStringLiteral("error.vault.outside_root"));
        return 2;
    }
    const QFileInfo info(abs);
    if (!info.exists() || !info.isFile()) {
        setError(QStringLiteral("error.file_not_found"));
        return 2;
    }
    const QString cleanAbs = QDir::cleanPath(info.absoluteFilePath());
    if (editorOpen() && !m_document->filePath().isEmpty()
        && QDir::cleanPath(QFileInfo(m_document->filePath()).absoluteFilePath()) == cleanAbs)
        return 0;
    if (editorOpen() && m_document->isModified()) {
        m_pendingOpenPath = cleanAbs;
        emit pendingVaultOpenChanged();
        return 1;
    }
    return openInVault(cleanAbs);
}

int AppController::openPendingVaultFile()
{
    if (m_pendingOpenPath.isEmpty())
        return 0;
    const QString path = m_pendingOpenPath;
    m_pendingOpenPath.clear();
    emit pendingVaultOpenChanged();
    return openInVault(path);
}

int AppController::discardPendingVaultFile()
{
    if (m_pendingOpenPath.isEmpty())
        return 0;
    const QString path = m_pendingOpenPath;
    m_pendingOpenPath.clear();
    emit pendingVaultOpenChanged();
    return openInVault(path);
}

void AppController::cancelPendingVaultOpen()
{
    if (m_pendingOpenPath.isEmpty())
        return;
    m_pendingOpenPath.clear();
    emit pendingVaultOpenChanged();
}

void AppController::closeVaultFile()
{
    if (!vaultOpen())
        return;
    closeDocumentInternal();
}

void AppController::toggleMarkdownPreview()
{
    if (!markdownPreviewAvailable())
        return;
    m_markdownPreview = !m_markdownPreview;
    emit previewModeChanged();
}

void AppController::buildEncodingChoices()
{
    m_encodingChoices.clear();
    QVector<TextCodec::Encoding> ordered;
    ordered.append(m_suggestedEncoding);
    for (TextCodec::Encoding encoding : TextCodec::manualChoices()) {
        if (encoding != m_suggestedEncoding)
            ordered.append(encoding);
    }
    for (TextCodec::Encoding encoding : ordered) {
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), TextCodec::name(encoding));
        entry.insert(QStringLiteral("label"), TextCodec::label(encoding));
        entry.insert(QStringLiteral("recommended"), encoding == m_suggestedEncoding);
        m_encodingChoices.append(entry);
    }
}

void AppController::confirmEncoding(const QString &encodingId)
{
    if (m_pendingEncodingPath.isEmpty())
        return;

    TextCodec::Encoding encoding = TextCodec::Encoding::Utf8;
    if (!TextCodec::fromName(encodingId, &encoding)) {
        setError(QStringLiteral("error.decode_failed"), QStringLiteral("Unknown encoding: %1").arg(encodingId));
        return;
    }
    const QString path = m_pendingEncodingPath;
    openFileWithEncoding(path, encoding, vaultOpen());
}

void AppController::cancelEncodingChoice()
{
    if (m_pendingEncodingPath.isEmpty())
        return;
    m_pendingEncodingPath.clear();
    m_encodingChoices.clear();
    emit encodingChoiceChanged();
}

void AppController::selectFolder(const QString &pathOrUrl)
{
    const QString path = localPath(pathOrUrl);
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists() || !info.isDir()) {
        setError(QStringLiteral("error.folder_not_found"));
        return;
    }

    const QString canonical = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath()
                                                                 : info.canonicalFilePath();
    closeDocumentInternal();
    if (!m_vault->open(canonical)) {
        setError(QStringLiteral("error.folder_not_found"));
        return;
    }
    if (m_settings)
        m_settings->addRecentFolder(canonical);
    clearErrorInternal();
    setSelection(QStringLiteral("folder"), canonical);
}

void AppController::openRecentFolder(const QString &pathOrUrl)
{
    const QString path = localPath(pathOrUrl);
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists() || !info.isDir()) {
        setError(QStringLiteral("error.recent_missing"));
        if (m_settings)
            m_settings->removeRecentFolder(pathOrUrl);
        return;
    }
    selectFolder(path);
}

void AppController::selectClone()
{
    closeDocumentInternal();
    if (m_vault && m_vault->isOpen())
        m_vault->close();
    clearErrorInternal();
    setSelection(QStringLiteral("clone"), QString());
}

void AppController::removeRecentFolder(const QString &path)
{
    if (m_settings)
        m_settings->removeRecentFolder(path);
}

void AppController::goHome()
{
    closeDocumentInternal();
    if (m_vault && m_vault->isOpen())
        m_vault->close();
    clearErrorInternal();
    setSelection(QString(), QString());
}

int AppController::saveDocument(int flags)
{
    if (!m_document || !editorOpen()) {
        setError(QStringLiteral("error.save_failed"), QStringLiteral("No open document."));
        return 4;
    }
    if (m_search && (m_search->replaceAllRunning() || m_search->replaceAllConfirmVisible())) {
        setError(QStringLiteral("error.save_failed"), QStringLiteral("Replace all is in progress."));
        return 4;
    }

    FileIO::SaveOptions options;
    options.allowInPlace = (flags & SaveAllowInPlace) != 0;
    options.forceOverwrite = (flags & SaveForceOverwrite) != 0;
    const bool normalizeMixed = (flags & SaveNormalizeMixed) != 0;

    const TextDocument::SaveOutcome outcome = m_document->save(options, normalizeMixed);
    switch (outcome.status) {
    case TextDocument::SaveStatus::Ok:
        clearErrorInternal();
        refreshDocumentFacts();
        emit editorStateChanged();
        if (m_vault && m_vault->isOpen())
            m_vault->refresh();
        return 0;
    case TextDocument::SaveStatus::Conflict:
        setError(QStringLiteral("error.save_conflict"), outcome.error);
        return 1;
    case TextDocument::SaveStatus::NeedsInPlace:
        setError(QStringLiteral("error.save_metadata"), outcome.error);
        return 2;
    case TextDocument::SaveStatus::MixedLineEndings:
        return 3;
    case TextDocument::SaveStatus::Error:
        setError(QStringLiteral("error.save_failed"), outcome.error);
        return 4;
    }
    setError(QStringLiteral("error.save_failed"), QStringLiteral("Unknown save result."));
    return 4;
}

bool AppController::reloadDocument()
{
    if (!m_document || !editorOpen())
        return false;
    if (!m_document->reloadFromDisk()) {
        setError(QStringLiteral("error.reload_failed"), QStringLiteral("Cannot reload the file from disk."));
        return false;
    }
    clearErrorInternal();
    refreshDocumentFacts();
    emit editorStateChanged();
    return true;
}

void AppController::undoDocument()
{
    if (m_document)
        m_document->undo();
}

void AppController::redoDocument()
{
    if (m_document)
        m_document->redo();
}
