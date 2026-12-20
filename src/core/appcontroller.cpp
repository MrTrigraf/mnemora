#include "appcontroller.h"
#include "language.h"
#include "settings.h"
#include "vaultutils.h"
#include "../images/imageutils.h"

#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QUrl>
#include <QVariantMap>
#include <cerrno>
#include <sys/stat.h>

AppController::AppController(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_images(new ImageUtils::ImageCache(this)),
      m_document(new TextDocument(this)),
      m_search(new SearchController(m_document, this)), m_vault(new VaultController(this)),
      m_notes(new NoteIndex(this)), m_git(new GitService(this)),
      m_picker(new FileBrowser(this))
{
    if (m_settings) {
        connect(m_settings, &Settings::recentFoldersChanged,
                this, &AppController::recentFoldersChanged);
        connect(m_settings, &Settings::markdownPreviewDefaultChanged, this, [this] {
            if (!m_settings || !markdownPreviewAvailable())
                return;
            m_markdownPreview = m_settings->markdownPreviewDefault();
            emit previewModeChanged();
        });
    }
    m_markdownPreview = m_settings ? m_settings->markdownPreviewDefault() : true;

    connect(m_images, &ImageUtils::ImageCache::changed, this, [this] {
        if (m_imageViewerOpen)
            refreshImageViewerState();
    });

    connect(m_vault, &VaultController::showHiddenChanged, this, [this] {
        if (m_notes)
            m_notes->setShowHidden(m_vault->showHidden());
    });
    connect(m_vault, &VaultController::refreshed, this, [this] {
        if (m_notes)
            m_notes->notifyVaultChanged();
        if (m_git)
            m_git->notifyVaultChanged();
        if (m_images)
            m_images->invalidateAll();
    });
    connect(m_vault, &VaultController::contentRefreshed, this, [this] {
        if (m_notes)
            m_notes->notifyContentChanged();
        if (m_git)
            m_git->notifyVaultChanged();
    });

    connect(m_git, &GitService::errorOccurred, this,
            [this](const QString &key, const QString &detail) { setError(key, detail); });
    connect(m_git, &GitService::worktreeChanged, this, [this] {
        if (m_vault && m_vault->isOpen())
            m_vault->refresh();
        if (m_notes)
            m_notes->notifyVaultChanged();
        if (m_images)
            m_images->invalidateAll();
        if (m_document && !m_document->filePath().isEmpty()) {
            if (!m_document->isModified()) {
                const QString vaultRoot = (m_vault && m_vault->isOpen()) ? m_vault->rootPath()
                                                                         : QString();
                if (m_document->reloadFromDisk(vaultRoot)) {
                    refreshDocumentFacts();
                    emit editorStateChanged();
                }
            } else {
                m_document->refreshExternalState();
                emit editorStateChanged();
            }
        }
    });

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
        m_largeFileHighlighting = false;
        refreshDocumentFacts();
        emit documentChanged();
        emit editorStateChanged();
        emit editorChanged();
    });

    connect(m_vault, &VaultController::errorOccurred, this,
            [this](const QString &key, const QString &detail) { setError(key, detail); });
    connect(m_vault, &VaultController::pathMoved, this,
            [this](const QString &oldAbsPath, const QString &newAbsPath) {
                if (m_images)
                    m_images->invalidateAll();
                if (m_document && !m_document->filePath().isEmpty()) {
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
                    }
                    if (!target.isEmpty()) {
                        m_document->retargetFile(target);
                        if (m_selectedKind == QStringLiteral("file"))
                            setSelection(QStringLiteral("file"), target);
                        refreshDocumentFacts();
                        emit editorStateChanged();
                    }
                }
                if (m_notes && vaultOpen()) {
                    const bool openExists = m_document && !m_document->filePath().isEmpty();
                    const QString openAbs = openExists
                                                ? QDir::cleanPath(QFileInfo(m_document->filePath()).absoluteFilePath())
                                                : QString();
                    const bool openModified = openExists && m_document->isModified();
                    const QString openText = openExists ? m_document->text() : QString();
                    QString updatedOpen;
                    QStringList errors;
                    m_notes->rewriteLinksAfterMove(oldAbsPath, newAbsPath, openAbs,
                                                   openModified, openText, &updatedOpen, &errors);
                    if (openExists && openModified && !updatedOpen.isEmpty() && updatedOpen != openText) {
                        m_document->beginEditGroup();
                        m_document->edit(0, m_document->length(), updatedOpen);
                        m_document->endEditGroup();
                        emit editorStateChanged();
                    } else if (openExists && !openModified
                               && openAbs.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
                        if (m_document->reloadFromDisk(m_vault->rootPath())) {
                            refreshDocumentFacts();
                            emit editorStateChanged();
                        }
                    }
                    if (!errors.isEmpty())
                        setError(QStringLiteral("error.links_update_failed"), errors.join(QStringLiteral("; ")));
                }
            });
    connect(m_vault, &VaultController::pathRemoved, this,
            [this](const QString &absPath) {
                if (m_notes)
                    m_notes->notifyVaultChanged();
                if (m_images)
                    m_images->invalidateAll();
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
        highlightingEnabled = language != LanguageId::Plain
                              && (!m_document->isLargeFileMode() || m_largeFileHighlighting);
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

void AppController::reportError(const QString &key, const QString &detail)
{
    setError(key, detail);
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
    const QString vaultRoot = (vaultMode && m_vault && m_vault->isOpen())
                                  ? m_vault->rootPath()
                                  : QString();
    const TextDocument::OpenOutcome outcome = m_document->openFile(path, forcedEncoding, vaultRoot);
    switch (outcome.status) {
    case TextDocument::OpenStatus::Ok:
        m_pendingEncodingPath.clear();
        m_encodingChoices.clear();
        emit encodingChoiceChanged();
        clearErrorInternal();
        m_markdownPreview = m_settings ? m_settings->markdownPreviewDefault() : true;
        emit previewModeChanged();
        if (vaultMode) {
            if (m_selectedKind != QStringLiteral("folder"))
                setSelection(QStringLiteral("folder"), m_vault->rootPath());
            applyPendingReveal();
        } else {
            if (m_vault && m_vault->isOpen())
                m_vault->close();
            if (m_notes)
                m_notes->setVaultRoot(QString());
            if (m_git)
                m_git->setVaultRoot(QString());
            if (m_images)
                m_images->setVaultRoot(QString());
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
    if (ImageUtils::isImageName(path)) {
        const QString abs = QDir::cleanPath(info.absoluteFilePath());
        struct stat st{};
        bool exists = false;
        QString statError;
        if (!VaultUtils::lstatAbsoluteNoFollow(abs, &st, &exists, &statError) || !exists
            || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
            setError(statError.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive)
                         ? QStringLiteral("image.error.security")
                         : QStringLiteral("image.error.invalid"),
                     statError);
            return;
        }
        openImageViewer(abs, QString(), false);
        return;
    }
    if (m_imageViewerOpen)
        closeImageViewer();
    openFileWithEncoding(info.absoluteFilePath(), std::nullopt, false);
}

int AppController::openInVault(const QString &absPath)
{
    if (!vaultOpen())
        return 2;
    return openFileWithEncoding(absPath, std::nullopt, true);
}

int AppController::openVaultFileInternal(const QString &relPath, int line, const QString &heading)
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
    if (ImageUtils::isImageName(relPath)) {
        struct stat st{};
        bool exists = false;
        QString lstatError;
        if (!VaultUtils::lstatInsideRoot(m_vault->rootPath(), relPath, &st, &exists, &lstatError)
            || !exists || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
            setError(QStringLiteral("image.error.security"), lstatError);
            return 2;
        }
        openImageViewer(abs, relPath, true);
        return 0;
    }
    if (m_imageViewerOpen)
        closeImageViewer();
    const QString cleanAbs = QDir::cleanPath(info.absoluteFilePath());
    if (editorOpen() && !m_document->filePath().isEmpty()
        && QDir::cleanPath(QFileInfo(m_document->filePath()).absoluteFilePath()) == cleanAbs) {
        if (line >= 0 || !heading.isEmpty()) {
            m_pendingOpenLine = line;
            m_pendingHeading = heading;
            applyPendingReveal();
        }
        return 0;
    }
    m_pendingOpenLine = line;
    m_pendingHeading = heading;
    if (editorOpen() && m_document->isModified()) {
        m_pendingOpenPath = cleanAbs;
        emit pendingVaultOpenChanged();
        return 1;
    }
    return openInVault(cleanAbs);
}

int AppController::openVaultFile(const QString &relPath)
{
    return openVaultFileInternal(relPath, -1, QString());
}

int AppController::openVaultFileAtLine(const QString &relPath, int line)
{
    return openVaultFileInternal(relPath, qMax(0, line), QString());
}

int AppController::openNoteLink(const QString &target)
{
    if (!vaultOpen() || !m_vault || !m_notes)
        return 2;
    QString raw = target.trimmed();
    const int pipe = raw.indexOf(QLatin1Char('|'));
    if (pipe >= 0)
        raw = raw.left(pipe);
    QString noteTarget = raw;
    QString heading;
    const int hash = raw.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        noteTarget = raw.left(hash).trimmed();
        heading = raw.mid(hash + 1).trimmed();
    } else {
        noteTarget = raw.trimmed();
    }
    const QString currentRel = (!m_document->filePath().isEmpty())
                                   ? m_vault->relativePath(m_document->filePath())
                                   : QString();
    QString rel;
    if (noteTarget.isEmpty()) {
        if (currentRel.isEmpty()) {
            setError(QStringLiteral("error.note_not_found"));
            return 2;
        }
        rel = currentRel;
    } else {
        rel = m_notes->resolveWikiTarget(noteTarget, currentRel);
        if (rel.isEmpty()) {
            const QString last = noteTarget.mid(noteTarget.lastIndexOf(QLatin1Char('/')) + 1);
            const int dot = last.lastIndexOf(QLatin1Char('.'));
            if (dot > 0 && !last.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                return 2;
            QString stem = last;
            if (stem.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                stem.chop(3);
            const QString fileName = stem + QStringLiteral(".md");
            if (stem.isEmpty() || !VaultUtils::isValidName(fileName)) {
                setError(QStringLiteral("error.vault.invalid_name"));
                return 2;
            }
            const int slash = currentRel.lastIndexOf(QLatin1Char('/'));
            const QString parent = slash < 0 ? QString() : currentRel.left(slash);
            const int created = m_vault->createFile(parent, fileName);
            if (created != 0)
                return 2;
            rel = m_vault->selectedRelPath();
            if (rel.isEmpty()) {
                setError(QStringLiteral("error.vault.create_failed"));
                return 2;
            }
        }
    }
    return openVaultFileInternal(rel, -1, heading);
}

void AppController::applyPendingReveal()
{
    if (m_pendingHeading.isEmpty() && m_pendingOpenLine < 0)
        return;
    if (!m_pendingHeading.isEmpty()) {
        const QString heading = m_pendingHeading;
        m_pendingHeading.clear();
        m_pendingOpenLine = -1;
        const QString rel = (vaultOpen() && !m_document->filePath().isEmpty())
                                ? m_vault->relativePath(m_document->filePath())
                                : QString();
        const int line = (!rel.isEmpty() && m_notes) ? m_notes->headingLine(rel, heading) : -1;
        if (line >= 0)
            emit revealLineRequested(line);
        else
            setError(QStringLiteral("error.heading_not_found"), heading);
        return;
    }
    if (m_pendingOpenLine >= 0) {
        const int line = m_pendingOpenLine;
        m_pendingOpenLine = -1;
        emit revealLineRequested(line);
    }
}

int AppController::openPendingVaultFile()
{
    if (m_pendingOpenPath.isEmpty())
        return 0;
    const QString path = m_pendingOpenPath;
    m_pendingOpenPath.clear();
    emit pendingVaultOpenChanged();
    const int result = openInVault(path);
    if (result != 0) {
        m_pendingHeading.clear();
        m_pendingOpenLine = -1;
    }
    return result;
}

int AppController::discardPendingVaultFile()
{
    if (m_pendingOpenPath.isEmpty())
        return 0;
    const QString path = m_pendingOpenPath;
    m_pendingOpenPath.clear();
    emit pendingVaultOpenChanged();
    const int result = openInVault(path);
    if (result != 0) {
        m_pendingHeading.clear();
        m_pendingOpenLine = -1;
    }
    return result;
}

void AppController::cancelPendingVaultOpen()
{
    const bool hadPending = !m_pendingOpenPath.isEmpty();
    m_pendingOpenPath.clear();
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
    if (hadPending)
        emit pendingVaultOpenChanged();
}

void AppController::closeVaultFile()
{
    if (!vaultOpen())
        return;
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
    closeDocumentInternal();
    if (m_notes)
        m_notes->notifyVaultChanged();
}

void AppController::closeImageViewer()
{
    if (!m_imageViewerOpen)
        return;
    m_imageViewerOpen = false;
    m_imageViewerLoading = false;
    m_imageViewerVault = false;
    m_imageViewerTitle.clear();
    m_imageViewerSubtitle.clear();
    m_imageViewerKey.clear();
    m_imageViewerAbsPath.clear();
    m_imageViewerRelPath.clear();
    m_imageViewerErrorKey.clear();
    m_imageViewerErrorDetail.clear();
    ++m_imageViewerRevision;
    emit imageViewerChanged();
}

void AppController::openImageViewer(const QString &absPath, const QString &relPath,
                                    bool vaultMode)
{
    m_imageViewerOpen = true;
    m_imageViewerVault = vaultMode;
    m_imageViewerAbsPath = absPath;
    m_imageViewerRelPath = relPath;
    m_imageViewerTitle = QFileInfo(absPath).fileName();
    m_imageViewerSubtitle = vaultMode ? relPath : absPath;
    m_imageViewerKey = vaultMode ? ImageUtils::ImageRequest::vaultKey(relPath)
                                 : ImageUtils::ImageRequest::fileKey(absPath);
    m_imageViewerErrorKey.clear();
    m_imageViewerErrorDetail.clear();
    m_imageViewerLoading = true;
    ++m_imageViewerRevision;
    requestImageViewerImage();
}

void AppController::requestImageViewerImage()
{
    if (!m_imageViewerOpen || !m_images || m_imageViewerKey.isEmpty())
        return;
    ImageUtils::ImageRequest request;
    request.key = m_imageViewerKey;
    request.extension = ImageUtils::canonicalExtensionForName(m_imageViewerAbsPath);
    if (m_imageViewerVault) {
        request.kind = ImageUtils::ImageRequest::Kind::VaultFile;
        request.relPath = m_imageViewerRelPath;
    } else {
        request.kind = ImageUtils::ImageRequest::Kind::SingleFile;
        request.absPath = m_imageViewerAbsPath;
    }
    const ImageUtils::ImageResult result = m_images->request(request);
    applyImageViewerResult(result);
}

void AppController::applyImageViewerResult(const ImageUtils::ImageResult &result)
{
    m_imageViewerLoading = result.state == ImageUtils::ImageResult::State::Loading;
    if (result.state == ImageUtils::ImageResult::State::Error) {
        m_imageViewerErrorKey = result.errorKey.isEmpty()
                                    ? QStringLiteral("image.error.invalid")
                                    : result.errorKey;
        m_imageViewerErrorDetail = result.errorDetail;
    } else {
        m_imageViewerErrorKey.clear();
        m_imageViewerErrorDetail.clear();
    }
    ++m_imageViewerRevision;
    emit imageViewerChanged();
}

void AppController::refreshImageViewerState()
{
    if (!m_imageViewerOpen || !m_images || m_imageViewerKey.isEmpty())
        return;
    if (!m_images->hasKey(m_imageViewerKey)) {
        requestImageViewerImage();
        return;
    }
    applyImageViewerResult(m_images->cachedResult(m_imageViewerKey));
}

void AppController::toggleMarkdownPreview()
{
    if (!markdownPreviewAvailable())
        return;
    m_markdownPreview = !m_markdownPreview;
    emit previewModeChanged();
}

void AppController::toggleLargeFileHighlighting()
{
    if (!m_document || !m_document->isLargeFileMode()
        || m_languageId == QStringLiteral("plain")) {
        return;
    }
    m_largeFileHighlighting = !m_largeFileHighlighting;
    refreshDocumentFacts();
}

int AppController::setNoteIcon(const QString &relPath, const QString &iconName, bool isDir)
{
    if (!vaultOpen() || !m_vault || !m_notes)
        return 2;
    const QString abs = m_vault->absolutePath(relPath);
    if (abs.isEmpty()) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const bool openSame = editorOpen() && !m_document->filePath().isEmpty()
                          && QDir::cleanPath(QFileInfo(m_document->filePath()).absoluteFilePath())
                                 == QDir::cleanPath(QFileInfo(abs).absoluteFilePath());
    if (openSame && m_document->isModified()) {
        setError(QStringLiteral("error.icon_unsaved"));
        return 2;
    }
    QString error;
    if (!m_notes->setIcon(relPath, iconName, isDir, &error)) {
        setError(QStringLiteral("error.icon_failed"), error);
        return 2;
    }
    if (openSame) {
        if (m_document->reloadFromDisk(m_vault->rootPath())) {
            refreshDocumentFacts();
            emit editorStateChanged();
        }
    }
    clearErrorInternal();
    return 0;
}

int AppController::createFileFromTemplate(const QString &parentRelPath, const QString &name,
                                          const QString &templateRel)
{
    if (!vaultOpen() || !m_vault || !m_notes)
        return 2;
    const QString trimmed = name.trimmed();
    if (!VaultUtils::isValidName(trimmed)) {
        setError(QStringLiteral("error.vault.invalid_name"));
        return 2;
    }
    QString title = trimmed;
    if (title.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        title.chop(3);
    QString templateError;
    const QString content = m_notes->renderTemplate(templateRel, title, &templateError);
    if (!templateError.isEmpty()) {
        setError(QStringLiteral("error.template_failed"), templateError);
        return 2;
    }
    const int created = m_vault->createFileWithContent(parentRelPath, trimmed,
                                                       content.toUtf8());
    if (created != 0)
        return created;
    m_notes->notifyVaultChanged();
    clearErrorInternal();
    return 0;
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

bool AppController::activeMarkdownNote(QString *noteRelOut) const
{
    if (noteRelOut)
        noteRelOut->clear();
    if (!m_document || m_document->filePath().isEmpty()
        || !m_document->filePath().endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        return false;
    }
    if (vaultOpen()) {
        const QString rel = m_vault->relativePath(m_document->filePath());
        if (rel.isEmpty())
            return false;
        if (noteRelOut)
            *noteRelOut = rel;
        return true;
    }
    return true;
}

void AppController::offerPendingImage(const QByteArray &bytes, const QString &fileName,
                                      const QString &extension, const QString &sourcePath)
{
    m_pendingImageBytes = bytes;
    m_pendingImageName = ImageUtils::sanitizeImageFileName(fileName, extension);
    m_pendingImageExtension = ImageUtils::canonicalExtensionForName(m_pendingImageName);
    if (m_pendingImageExtension.isEmpty())
        m_pendingImageExtension = extension.toLower();
    m_pendingImageSourcePath = sourcePath;
    m_pendingImageSave = true;
    if (!vaultOpen()) {
        m_pendingImageSave = false;
        m_pendingImageBytes.clear();
        m_pendingImageSourcePath.clear();
        setError(QStringLiteral("image.error.too_large_single"));
        return;
    }
    emit pendingImageSaveRequested();
}

QString AppController::imageLinkForRel(const QString &relPath) const
{
    if (!vaultOpen() || !m_notes)
        return {};
    QString noteRel;
    if (!activeMarkdownNote(&noteRel))
        return {};
    return m_notes->imageLinkForRel(relPath, noteRel);
}

bool AppController::insertImageLinkForRel(const QString &relPath)
{
    const QString link = imageLinkForRel(relPath);
    if (link.isEmpty()) {
        setError(QStringLiteral("image.error.no_note"));
        return false;
    }
    emit insertTextRequested(link);
    return true;
}

bool AppController::copyImageLinkForRel(const QString &relPath)
{
    const QString link = imageLinkForRel(relPath);
    if (link.isEmpty()) {
        setError(QStringLiteral("image.error.no_note"));
        return false;
    }
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(link);
    return true;
}

bool AppController::insertImageLinkFromPath(const QString &inputPath)
{
    QString noteRel;
    if (!activeMarkdownNote(&noteRel)) {
        setError(QStringLiteral("image.error.no_note"));
        return false;
    }
    QString path = localPath(inputPath);
    if (path.isEmpty() || path.contains(QStringLiteral("://"))) {
        setError(QStringLiteral("image.error.invalid"));
        return false;
    }
    if (vaultOpen()) {
        const QString root = m_vault->rootPath();
        QString rel;
        bool ok = false;
        const QFileInfo info(path);
        if (info.isAbsolute()) {
            const QString cleanAbs = QDir::cleanPath(info.absoluteFilePath());
            if (!VaultUtils::pathInside(cleanAbs, root) || cleanAbs == root) {
                setError(QStringLiteral("error.vault.outside_root"));
                return false;
            }
            rel = VaultUtils::cleanRelPath(cleanAbs.mid(root.size() + 1), &ok);
            if (!ok) {
                setError(QStringLiteral("error.vault.outside_root"));
                return false;
            }
        } else {
            rel = VaultUtils::cleanRelPath(path, &ok);
            if (!ok) {
                setError(QStringLiteral("error.vault.outside_root"));
                return false;
            }
        }
        if (rel.isEmpty()) {
            setError(QStringLiteral("error.vault.outside_root"));
            return false;
        }
        if (!ImageUtils::isImageName(rel)) {
            setError(QStringLiteral("image.error.unsupported"));
            return false;
        }
        struct stat st{};
        bool exists = false;
        QString statError;
        const bool statOk = VaultUtils::lstatInsideRoot(root, rel, &st, &exists, &statError);
        if (!statOk || !exists || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
            const bool symlinkRejected = !statOk || S_ISLNK(st.st_mode)
                || statError.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive);
            if (!exists && statOk && statError.isEmpty())
                setError(QStringLiteral("image.error.not_found"));
            else if (symlinkRejected)
                setError(QStringLiteral("image.error.security"), statError);
            else
                setError(QStringLiteral("image.error.invalid"), statError);
            return false;
        }
        const QString link = m_notes->imageLinkForRel(rel, noteRel);
        if (link.isEmpty()) {
            setError(QStringLiteral("image.error.invalid"));
            return false;
        }
        emit insertTextRequested(link);
        return true;
    }

    const QString notePath = m_document ? m_document->filePath() : QString();
    const QString noteDir = QFileInfo(notePath).absolutePath();
    if (!QFileInfo(path).isAbsolute())
        path = QDir(noteDir).filePath(path);
    path = QDir::cleanPath(path);
    struct stat st{};
    bool exists = false;
    QString statError;
    if (!VaultUtils::lstatAbsoluteNoFollow(path, &st, &exists, &statError)
        || !exists || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
        setError(statError.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive)
                     ? QStringLiteral("image.error.security")
                     : !exists && statError.isEmpty() ? QStringLiteral("image.error.not_found")
                                                      : QStringLiteral("image.error.invalid"),
                 statError);
        return false;
    }
    if (!ImageUtils::isImageName(path)) {
        setError(QStringLiteral("image.error.unsupported"));
        return false;
    }
    const QString relativeRaw = QDir(noteDir).relativeFilePath(path);
    if (relativeRaw.isEmpty() || relativeRaw.startsWith(QLatin1Char('/'))) {
        setError(QStringLiteral("image.error.invalid"));
        return false;
    }
    const QString dest = QString::fromLatin1(QUrl::toPercentEncoding(relativeRaw, "/-._~"));
    QString alt = QFileInfo(path).completeBaseName();
    alt.replace(QLatin1Char(']'), QStringLiteral("\\]"));
    if (alt.isEmpty())
        alt = QStringLiteral("image");
    emit insertTextRequested(QStringLiteral("![") + alt + QStringLiteral("](") + dest
                             + QLatin1Char(')'));
    return true;
}

QString AppController::imageLinkTargetForPath(const QString &inputPath, bool wikilink) const
{
    if (!vaultOpen() || !m_notes)
        return {};
    QString noteRel;
    if (!activeMarkdownNote(&noteRel))
        return {};
    const QString path = localPath(inputPath);
    const QString rel = m_vault->relativePath(path);
    if (rel.isEmpty() || !ImageUtils::isImageName(rel))
        return {};
    struct stat st{};
    bool exists = false;
    if (!VaultUtils::lstatInsideRoot(m_vault->rootPath(), rel, &st, &exists, nullptr)
        || !exists || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
        return {};
    }
    if (wikilink)
        return rel;
    const QString relative = m_notes->relativePathBetween(
        QFileInfo(noteRel).path() == QStringLiteral(".") ? QString() : QFileInfo(noteRel).path(),
        rel);
    return QString::fromLatin1(QUrl::toPercentEncoding(relative, "/-._~"));
}

void AppController::handleImageData(const QByteArray &bytes, const QString &fileName,
                                    const QString &extension)
{
    if (bytes.size() > ImageUtils::MaxImageFileBytes) {
        setError(QStringLiteral("image.error.too_large_file"));
        return;
    }
    QString ext = extension.trimmed().toLower();
    if (ext.isEmpty())
        ext = ImageUtils::canonicalExtensionForName(fileName);
    if (ext.isEmpty() || !ImageUtils::isImageName(QStringLiteral("x.") + ext)) {
        setError(QStringLiteral("image.error.unsupported"));
        return;
    }
    const QString canonicalExt = ImageUtils::canonicalExtensionForName(QStringLiteral("x.") + ext);
    QString probeKey;
    QString probeDetail;
    if (!ImageUtils::probeImage(bytes, canonicalExt, true, &probeKey, &probeDetail)) {
        if (probeKey == QStringLiteral("image.error.too_large_file")
            || probeKey == QStringLiteral("image.error.too_large_pixels")) {
            offerPendingImage(bytes, fileName, canonicalExt, QString());
        } else {
            setError(probeKey.isEmpty() ? QStringLiteral("image.error.invalid") : probeKey,
                     probeDetail);
        }
        return;
    }
    const QString mime = ImageUtils::mimeForName(QStringLiteral("x.") + canonicalExt);
    const QString uri = ImageUtils::makeDataUri(bytes, mime);
    QString alt = QFileInfo(fileName).completeBaseName();
    if (alt.isEmpty())
        alt = QStringLiteral("image");
    alt.replace(QLatin1Char(']'), QStringLiteral("\\]"));
    alt.replace(QLatin1Char('\n'), QLatin1Char(' '));
    emit insertTextRequested(QStringLiteral("![") + alt + QStringLiteral("](") + uri
                             + QLatin1Char(')'));
}

void AppController::handleClipboardImage()
{
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return;
    const QImage image = clipboard->image();
    if (image.isNull())
        return;
    const qint64 pixels = static_cast<qint64>(image.width()) * image.height();
    if (pixels <= 0 || pixels > ImageUtils::MaxDecodePixels) {
        setError(QStringLiteral("image.error.too_large_pixels"));
        return;
    }
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        setError(QStringLiteral("image.error.invalid"));
        return;
    }
    buffer.close();
    handleImageData(png, QStringLiteral("image.png"), QStringLiteral("png"));
}

void AppController::handleImageFilePaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    QStringList links;
    for (const QString &raw : paths) {
        const QString path = localPath(raw);
        if (path.isEmpty())
            continue;
        struct stat st{};
        if (!VaultUtils::lstatPath(path, &st) || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
            setError(S_ISLNK(st.st_mode) ? QStringLiteral("image.error.security")
                                         : QStringLiteral("image.error.not_found"));
            return;
        }
        const QString ext = ImageUtils::canonicalExtensionForName(path);
        if (ext.isEmpty()) {
            setError(QStringLiteral("image.error.unsupported"));
            return;
        }
        if (vaultOpen() && m_notes) {
            const QString rel = m_vault->relativePath(path);
            if (!rel.isEmpty() && ImageUtils::isImageName(rel)) {
                QString noteRel;
                if (activeMarkdownNote(&noteRel)) {
                    const QString link = m_notes->imageLinkForRel(rel, noteRel);
                    if (!link.isEmpty()) {
                        links.append(link);
                        continue;
                    }
                }
            }
        }
        const QString fileName = QFileInfo(path).fileName();
        if (st.st_size > ImageUtils::MaxEmbeddedBytes) {
            if (st.st_size > ImageUtils::MaxImageFileBytes) {
                setError(QStringLiteral("image.error.too_large_file"));
                return;
            }
            offerPendingImage(QByteArray(), fileName, ext, path);
            return;
        }
        QByteArray bytes;
        QString readError;
        if (!VaultUtils::readAbsoluteNoFollow(path, ImageUtils::MaxEmbeddedBytes, &bytes,
                                              &readError)) {
            setError(readError.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive)
                         ? QStringLiteral("image.error.security")
                         : QStringLiteral("image.error.invalid"),
                     readError);
            return;
        }
        QString probeKey;
        QString probeDetail;
        if (!ImageUtils::probeImage(bytes, ext, true, &probeKey, &probeDetail)) {
            if (probeKey == QStringLiteral("image.error.too_large_pixels")
                || probeKey == QStringLiteral("image.error.too_large_file")) {
                offerPendingImage(bytes, fileName, ext, QString());
            } else {
                setError(probeKey.isEmpty() ? QStringLiteral("image.error.invalid") : probeKey,
                         probeDetail);
            }
            return;
        }
        const QString uri = ImageUtils::makeDataUri(
            bytes, ImageUtils::mimeForName(QStringLiteral("x.") + ext));
        QString alt = QFileInfo(fileName).completeBaseName();
        if (alt.isEmpty())
            alt = QStringLiteral("image");
        alt.replace(QLatin1Char(']'), QStringLiteral("\\]"));
        alt.replace(QLatin1Char('\n'), QLatin1Char(' '));
        links.append(QStringLiteral("![") + alt + QStringLiteral("](") + uri + QLatin1Char(')'));
    }
    if (!links.isEmpty())
        emit insertTextRequested(links.join(QLatin1Char('\n')));
}

void AppController::handleImageBase64(const QString &base64, const QString &fileName,
                                      const QString &extension)
{
    const qint64 maxBase64Chars =
        ((ImageUtils::MaxImageFileBytes + 2) / 3) * 4 + 4096;
    if (base64.size() > maxBase64Chars) {
        setError(QStringLiteral("image.error.too_large_file"));
        return;
    }
    const QByteArray bytes = QByteArray::fromBase64(base64.toLatin1());
    if (bytes.isEmpty()) {
        setError(QStringLiteral("image.error.invalid"));
        return;
    }
    handleImageData(bytes, fileName, extension);
}

bool AppController::savePendingImageToFolder(const QString &destDirRel)
{
    if (!m_pendingImageSave || !vaultOpen()) {
        setError(QStringLiteral("image.error.invalid"));
        return false;
    }
    QString savedRel;
    int result = 2;
    if (!m_pendingImageSourcePath.isEmpty()) {
        result = m_vault->saveImageFromAbsolute(m_pendingImageSourcePath, destDirRel, &savedRel);
    } else {
        result = m_vault->saveImageBytesToDir(destDirRel, m_pendingImageName,
                                             m_pendingImageBytes, m_pendingImageExtension,
                                             &savedRel);
    }
    if (result != 0)
        return false;
    m_pendingImageSave = false;
    m_pendingImageBytes.clear();
    m_pendingImageSourcePath.clear();
    const QString link = imageLinkForRel(savedRel);
    if (!link.isEmpty())
        emit insertTextRequested(link);
    return true;
}

void AppController::cancelPendingImageSave()
{
    m_pendingImageSave = false;
    m_pendingImageBytes.clear();
    m_pendingImageSourcePath.clear();
    m_pendingImageName.clear();
    m_pendingImageExtension.clear();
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
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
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
    if (m_imageViewerOpen)
        closeImageViewer();
    closeDocumentInternal();
    if (!m_vault->open(canonical)) {
        if (m_git)
            m_git->setVaultRoot(QString());
        if (m_images)
            m_images->setVaultRoot(QString());
        setError(QStringLiteral("error.folder_not_found"));
        return;
    }
    if (m_images)
        m_images->setVaultRoot(canonical);
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
    if (m_notes) {
        m_notes->setVaultRoot(canonical);
        m_notes->setShowHidden(m_vault->showHidden());
    }
    if (m_git)
        m_git->setVaultRoot(canonical);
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
    if (m_notes)
        m_notes->setVaultRoot(QString());
    if (m_git)
        m_git->setVaultRoot(QString());
    if (m_images)
        m_images->setVaultRoot(QString());
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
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
    if (m_imageViewerOpen)
        closeImageViewer();
    closeDocumentInternal();
    if (m_vault && m_vault->isOpen())
        m_vault->close();
    if (m_notes)
        m_notes->setVaultRoot(QString());
    if (m_git)
        m_git->setVaultRoot(QString());
    if (m_images)
        m_images->setVaultRoot(QString());
    m_pendingHeading.clear();
    m_pendingOpenLine = -1;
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
    if (m_vault && m_vault->isOpen())
        options.vaultRoot = m_vault->rootPath();
    const bool normalizeMixed = (flags & SaveNormalizeMixed) != 0;

    const TextDocument::SaveOutcome outcome = m_document->save(options, normalizeMixed);
    switch (outcome.status) {
    case TextDocument::SaveStatus::Ok:
        clearErrorInternal();
        refreshDocumentFacts();
        emit editorStateChanged();
        if (m_notes)
            m_notes->notifyContentChanged();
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
    if (m_vault && m_vault->isOpen()
        && m_vault->relativePath(m_document->filePath()).isEmpty()) {
        setError(QStringLiteral("error.vault.outside_root"));
        return false;
    }
    const QString vaultRoot = (m_vault && m_vault->isOpen()) ? m_vault->rootPath() : QString();
    if (!m_document->reloadFromDisk(vaultRoot)) {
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
