#include "settings.h"
#include "paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

Settings::Settings(const QString &filePath, QObject *parent)
    : QObject(parent),
      m_filePath(filePath.isEmpty() ? AppPaths::settingsFile() : filePath)
{
    load();
}

void Settings::load()
{
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return;

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return;

    const QJsonArray folders = document.object().value(QStringLiteral("recentFolders")).toArray();
    QStringList loaded;
    for (const QJsonValue &value : folders) {
        if (!value.isString())
            continue;
        const QString folder = value.toString();
        if (folder.isEmpty() || loaded.contains(folder))
            continue;
        loaded.append(folder);
        if (loaded.size() >= MaxRecentFolders)
            break;
    }
    m_recentFolders = loaded;
}

bool Settings::save(QString *error) const
{
    const QFileInfo info(m_filePath);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = QStringLiteral("Cannot create settings directory: %1").arg(info.absolutePath());
        return false;
    }

    QJsonArray folders;
    for (const QString &folder : m_recentFolders)
        folders.append(folder);

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("recentFolders"), folders);

    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool Settings::addRecentFolder(const QString &folder)
{
    if (folder.isEmpty())
        return false;

    const QFileInfo info(folder);
    if (!info.exists() || !info.isDir())
        return false;

    const QString canonical = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath()
                                                                 : info.canonicalFilePath();
    QStringList updated = m_recentFolders;
    updated.removeAll(canonical);
    updated.prepend(canonical);
    while (updated.size() > MaxRecentFolders)
        updated.removeLast();

    if (updated == m_recentFolders)
        return true;

    m_recentFolders = updated;
    save();
    emit recentFoldersChanged();
    return true;
}

void Settings::removeRecentFolder(const QString &folder)
{
    if (!m_recentFolders.contains(folder))
        return;

    m_recentFolders.removeAll(folder);
    save();
    emit recentFoldersChanged();
}

void Settings::clearRecentFolders()
{
    if (m_recentFolders.isEmpty())
        return;

    m_recentFolders.clear();
    save();
    emit recentFoldersChanged();
}
