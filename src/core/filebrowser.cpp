#include "filebrowser.h"
#include "vaultutils.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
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

bool FileBrowser::setPath(const QString &path)
{
    if (path.isEmpty())
        return false;
    QFileInfo info(path);
    if (!info.exists())
        return false;
    if (!info.isDir()) {
        info = QFileInfo(info.absolutePath());
        if (!info.exists() || !info.isDir())
            return false;
    }
    const QString canonical = info.canonicalFilePath().isEmpty()
                                  ? QDir::cleanPath(info.absoluteFilePath())
                                  : info.canonicalFilePath();
    if (canonical == m_currentPath) {
        refresh();
        return true;
    }
    m_currentPath = canonical;
    rebuild();
    emit pathChanged();
    return true;
}

void FileBrowser::goUp()
{
    if (m_currentPath.isEmpty() || m_currentPath == QStringLiteral("/"))
        return;
    QDir dir(m_currentPath);
    if (!dir.cdUp())
        return;
    const QString parent = dir.absolutePath();
    if (parent == m_currentPath)
        return;
    m_currentPath = parent;
    rebuild();
    emit pathChanged();
}

void FileBrowser::refresh()
{
    rebuild();
    emit pathChanged();
}

QString FileBrowser::createFolder(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (!VaultUtils::isValidName(trimmed))
        return QStringLiteral("error.vault.invalid_name");
    if (m_currentPath.isEmpty())
        return QStringLiteral("error.vault.create_failed");
    const QString target = m_currentPath + QLatin1Char('/') + trimmed;
    if (QFileInfo::exists(target))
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

    QVariantMap rootCrumb;
    rootCrumb.insert(QStringLiteral("name"), QStringLiteral("/"));
    rootCrumb.insert(QStringLiteral("path"), QStringLiteral("/"));
    m_breadcrumbs.append(rootCrumb);

    if (m_currentPath.isEmpty() || m_currentPath == QStringLiteral("/")) {
        // Root breadcrumb already added.
    } else {
        QString accumulated;
        const QStringList parts = m_currentPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (const QString &part : parts) {
            accumulated += QLatin1Char('/') + part;
            QVariantMap crumb;
            crumb.insert(QStringLiteral("name"), part);
            crumb.insert(QStringLiteral("path"), accumulated);
            m_breadcrumbs.append(crumb);
        }
    }

    if (m_currentPath.isEmpty())
        return;

    m_columns.clear();
    for (int i = 0; i < m_breadcrumbs.size(); ++i) {
        const QVariantMap crumb = m_breadcrumbs.at(i).toMap();
        const QString path = crumb.value(QStringLiteral("path")).toString();
        if (i == 0 && path == QStringLiteral("/") && m_breadcrumbs.size() > 1)
            continue;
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
    QFileInfoList infos = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Readable,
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
        QVariantMap place;
        place.insert(QStringLiteral("labelKey"), labelKey);
        place.insert(QStringLiteral("path"), info.canonicalFilePath().isEmpty()
                                                 ? info.absoluteFilePath()
                                                 : info.canonicalFilePath());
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
