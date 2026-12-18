#include "filebrowser.h"
#include "vaultutils.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>

FileBrowser::FileBrowser(QObject *parent) : QObject(parent)
{
    rebuildPlaces();
    setPath(QDir::homePath());
}

QString FileBrowser::currentName() const
{
    if (m_currentPath.isEmpty() || m_currentPath == QStringLiteral("/"))
        return QStringLiteral("/");
    return QFileInfo(m_currentPath).fileName();
}

void FileBrowser::setErrorKey(const QString &key)
{
    if (m_errorKey == key)
        return;
    m_errorKey = key;
    emit errorChanged();
}

bool FileBrowser::setPath(const QString &path)
{
    if (path.isEmpty()) {
        setErrorKey(QStringLiteral("error.folder_not_found"));
        return false;
    }
    QFileInfo info(path);
    if (!info.exists()) {
        setErrorKey(QStringLiteral("error.folder_not_found"));
        return false;
    }
    if (!info.isDir()) {
        info = QFileInfo(info.absolutePath());
        if (!info.exists() || !info.isDir()) {
            setErrorKey(QStringLiteral("error.folder_not_found"));
            return false;
        }
    }
    if (!info.isReadable()) {
        setErrorKey(QStringLiteral("error.folder_access"));
        return false;
    }
    const QString canonical = info.canonicalFilePath().isEmpty()
                                  ? QDir::cleanPath(info.absoluteFilePath())
                                  : info.canonicalFilePath();
    setErrorKey({});
    if (canonical == m_currentPath) {
        refresh();
        return true;
    }
    m_currentPath = canonical;
    clearPreview();
    rebuild();
    emit pathChanged();
    return true;
}

bool FileBrowser::goTyped(const QString &text)
{
    m_typedSelection.clear();
    QString typed = text.trimmed();
    if (typed.startsWith(QStringLiteral("file://")))
        typed = QUrl(typed).toLocalFile();
    if (typed.isEmpty()) {
        setErrorKey(QStringLiteral("error.folder_not_found"));
        return false;
    }
    const QString home = QDir::homePath();
    if (typed == QStringLiteral("~")) {
        typed = home;
    } else if (typed.startsWith(QStringLiteral("~/"))) {
        typed = home + typed.mid(1);
    } else if (!typed.startsWith(QLatin1Char('/'))) {
        const QString base = m_currentPath.isEmpty() ? home : m_currentPath;
        typed = QDir(base).filePath(typed);
    }
    const QString clean = QDir::cleanPath(typed);
    const QFileInfo info(clean);
    if (info.exists() && info.isDir())
        return setPath(clean);
    if (info.exists() && info.isFile()) {
        const QString parent = info.absolutePath();
        const QString name = info.fileName();
        if (!setPath(parent))
            return false;
        m_typedSelection = QFileInfo(QDir(m_currentPath).filePath(name)).absoluteFilePath();
        return true;
    }
    setErrorKey(QStringLiteral("error.folder_not_found"));
    return false;
}

QString FileBrowser::takeTypedSelection()
{
    const QString path = m_typedSelection;
    m_typedSelection.clear();
    return path;
}

void FileBrowser::goUp()
{
    if (m_currentPath.isEmpty() || m_currentPath == QStringLiteral("/"))
        return;
    QDir dir(m_currentPath);
    if (!dir.cdUp())
        return;
    const QString parent = QFileInfo(dir.absolutePath()).canonicalFilePath().isEmpty()
                               ? QDir::cleanPath(dir.absolutePath())
                               : QFileInfo(dir.absolutePath()).canonicalFilePath();
    if (parent == m_currentPath)
        return;
    setErrorKey({});
    m_currentPath = parent;
    clearPreview();
    rebuild();
    emit pathChanged();
}

void FileBrowser::refresh()
{
    rebuild();
    refreshPreview();
    emit pathChanged();
}

void FileBrowser::clearPreview()
{
    if (m_previewPath.isEmpty() && m_previewEntries.isEmpty() && m_previewErrorKey.isEmpty())
        return;
    m_previewPath.clear();
    m_previewEntries.clear();
    m_previewErrorKey.clear();
    emit previewChanged();
}

void FileBrowser::refreshPreview()
{
    if (m_previewPath.isEmpty())
        return;
    const QFileInfo info(m_previewPath);
    if (!info.exists() || !info.isDir()) {
        clearPreview();
        return;
    }
    const QString nextError = info.isReadable() ? QString() : QStringLiteral("error.folder_access");
    const QVariantList nextEntries = nextError.isEmpty() ? readEntries(m_previewPath) : QVariantList();
    if (nextError == m_previewErrorKey && nextEntries == m_previewEntries)
        return;
    m_previewErrorKey = nextError;
    m_previewEntries = nextEntries;
    emit previewChanged();
}

void FileBrowser::setPreviewPath(const QString &path)
{
    QString nextPath;
    QString nextError;
    if (!path.isEmpty()) {
        const QFileInfo info(path);
        if (info.exists() && info.isDir()) {
            nextPath = info.canonicalFilePath().isEmpty()
                           ? QDir::cleanPath(info.absoluteFilePath())
                           : info.canonicalFilePath();
            if (!info.isReadable())
                nextError = QStringLiteral("error.folder_access");
        } else {
            nextError = QStringLiteral("error.folder_not_found");
        }
    }
    const QVariantList nextEntries = !nextPath.isEmpty() && nextError.isEmpty()
                                         ? readEntries(nextPath)
                                         : QVariantList();
    if (m_previewPath == nextPath && m_previewEntries == nextEntries
        && m_previewErrorKey == nextError)
        return;
    m_previewPath = nextPath;
    m_previewEntries = nextEntries;
    m_previewErrorKey = nextError;
    emit previewChanged();
}

QString FileBrowser::createFolder(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (!VaultUtils::isValidName(trimmed))
        return QStringLiteral("error.vault.invalid_name");
    if (m_currentPath.isEmpty())
        return QStringLiteral("error.vault.create_failed");
    const QString target = QDir(m_currentPath).filePath(trimmed);
    if (VaultUtils::entryExists(target))
        return QStringLiteral("error.vault.name_exists");
    if (!QDir().mkpath(target))
        return QStringLiteral("error.vault.create_failed");
    refresh();
    return {};
}

void FileBrowser::rebuild()
{
    m_entries.clear();
    m_breadcrumbs.clear();
    m_columns.clear();

    if (m_currentPath.isEmpty())
        return;

    auto appendCrumb = [this](const QString &name, const QString &path) {
        QVariantMap crumb;
        crumb.insert(QStringLiteral("name"), name);
        crumb.insert(QStringLiteral("path"), path);
        m_breadcrumbs.append(crumb);
    };

    const QString homeInfoPath = QDir::homePath();
    const QFileInfo homeInfo(homeInfoPath);
    const QString home = homeInfo.canonicalFilePath().isEmpty()
                             ? QDir::cleanPath(homeInfo.absoluteFilePath())
                             : homeInfo.canonicalFilePath();

    if (m_currentPath == home || m_currentPath.startsWith(home + QLatin1Char('/'))) {
        appendCrumb(QStringLiteral("~"), home);
        if (m_currentPath != home) {
            QString accumulated = home;
            const QString relative = m_currentPath.mid(home.size() + 1);
            const QStringList parts = relative.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            for (const QString &part : parts) {
                accumulated += QLatin1Char('/') + part;
                appendCrumb(part, accumulated);
            }
        }
    } else {
        appendCrumb(QStringLiteral("/"), QStringLiteral("/"));
        if (m_currentPath != QStringLiteral("/")) {
            QString accumulated;
            const QStringList parts = m_currentPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            for (const QString &part : parts) {
                accumulated += QLatin1Char('/') + part;
                appendCrumb(part, accumulated);
            }
        }
    }

    for (int i = 0; i < m_breadcrumbs.size(); ++i) {
        const QVariantMap crumb = m_breadcrumbs.at(i).toMap();
        const QString path = crumb.value(QStringLiteral("path")).toString();
        QVariantMap column;
        column.insert(QStringLiteral("path"), path);
        column.insert(QStringLiteral("name"), crumb.value(QStringLiteral("name")));
        column.insert(QStringLiteral("entries"), readEntries(path));
        column.insert(QStringLiteral("selectedPath"),
                      i + 1 < m_breadcrumbs.size()
                          ? m_breadcrumbs.at(i + 1).toMap().value(QStringLiteral("path")).toString()
                          : QString());
        m_columns.append(column);
    }
    if (!m_columns.isEmpty()) {
        m_entries = m_columns.last().toMap().value(QStringLiteral("entries")).toList();
    }
}

QVariantList FileBrowser::readEntries(const QString &path) const
{
    QVariantList result;
    if (path.isEmpty())
        return result;
    QDir dir(path);
    if (!dir.exists())
        return result;
    QFileInfoList infos = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                            QDir::DirsFirst);
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::stable_sort(infos.begin(), infos.end(), [&collator](const QFileInfo &a, const QFileInfo &b) {
        if (a.isDir() != b.isDir())
            return a.isDir();
        return collator.compare(a.fileName(), b.fileName()) < 0;
    });
    for (const QFileInfo &info : infos) {
        const QString name = info.fileName();
        if (name.startsWith(QLatin1Char('.')))
            continue;
        if (info.isSymLink() && !info.exists())
            continue;
        QVariantMap entry;
        entry.insert(QStringLiteral("name"), name);
        entry.insert(QStringLiteral("path"), info.absoluteFilePath());
        entry.insert(QStringLiteral("isDir"), info.isDir());
        entry.insert(QStringLiteral("size"), info.isDir() ? 0 : info.size());
        entry.insert(QStringLiteral("modified"),
                     info.lastModified().toLocalTime().toString(QStringLiteral("dd.MM.yyyy HH:mm")));
        result.append(entry);
    }
    return result;
}

void FileBrowser::rebuildPlaces()
{
    m_places.clear();
    auto addPlace = [this](const QString &labelKey, const QString &path, const QString &iconName) {
        if (path.isEmpty())
            return;
        const QFileInfo info(path);
        if (!info.exists() || !info.isDir())
            return;
        const QString canonical = info.canonicalFilePath().isEmpty()
                                      ? info.absoluteFilePath()
                                      : info.canonicalFilePath();
        for (const QVariant &existing : m_places) {
            if (existing.toMap().value(QStringLiteral("path")).toString() == canonical)
                return;
        }
        QVariantMap place;
        place.insert(QStringLiteral("labelKey"), labelKey);
        place.insert(QStringLiteral("path"), canonical);
        place.insert(QStringLiteral("iconName"), iconName);
        m_places.append(place);
    };
    addPlace(QStringLiteral("picker.home"), QDir::homePath(), QStringLiteral("home"));
    addPlace(QStringLiteral("picker.documents"),
             QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
             QStringLiteral("folder"));
    addPlace(QStringLiteral("picker.downloads"),
             QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
             QStringLiteral("folder"));
    addPlace(QStringLiteral("picker.root"), QStringLiteral("/"), QStringLiteral("folder"));
}
