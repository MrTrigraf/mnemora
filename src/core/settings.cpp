#include "settings.h"
#include "fileio.h"
#include "paths.h"

#include <QDir>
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
    const FileIO::ReadResult read = FileIO::readFile(m_filePath, 1024 * 1024);
    if (read.status != FileIO::ReadStatus::Ok)
        return;

    const QJsonDocument document = QJsonDocument::fromJson(read.bytes);
    if (!document.isObject())
        return;

    const QJsonObject root = document.object();
    const QJsonArray folders = root.value(QStringLiteral("recentFolders")).toArray();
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

    const QJsonObject geometry = root.value(QStringLiteral("window")).toObject();
    if (geometry.value(QStringLiteral("width")).toInt() >= 480
        && geometry.value(QStringLiteral("height")).toInt() >= 320) {
        m_windowX = geometry.value(QStringLiteral("x")).toInt();
        m_windowY = geometry.value(QStringLiteral("y")).toInt();
        m_windowWidth = geometry.value(QStringLiteral("width")).toInt();
        m_windowHeight = geometry.value(QStringLiteral("height")).toInt();
    }

    const int sidebar = root.value(QStringLiteral("sidebarWidth")).toInt();
    if (sidebar >= 140 && sidebar <= 800)
        m_sidebarWidth = sidebar;

    const QJsonValue scaleValue = root.value(QStringLiteral("textScale"));
    if (scaleValue.isDouble()) {
        const qreal scale = scaleValue.toDouble();
        if (scale >= 0.7 && scale <= 2.0)
            m_textScale = qRound(scale * 100.0) / 100.0;
    }
    if (root.value(QStringLiteral("showLineNumbers")).isBool()) {
        const bool legacy = root.value(QStringLiteral("showLineNumbers")).toBool();
        m_showLineNumbersMarkdown = legacy;
        m_showLineNumbersCode = legacy;
    }
    if (root.value(QStringLiteral("showLineNumbersMarkdown")).isBool())
        m_showLineNumbersMarkdown = root.value(QStringLiteral("showLineNumbersMarkdown")).toBool();
    if (root.value(QStringLiteral("showLineNumbersCode")).isBool())
        m_showLineNumbersCode = root.value(QStringLiteral("showLineNumbersCode")).toBool();
    if (root.value(QStringLiteral("markdownPreviewDefault")).isBool())
        m_markdownPreviewDefault = root.value(QStringLiteral("markdownPreviewDefault")).toBool();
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
    if (m_windowWidth > 0 && m_windowHeight > 0) {
        QJsonObject geometry;
        geometry.insert(QStringLiteral("x"), m_windowX);
        geometry.insert(QStringLiteral("y"), m_windowY);
        geometry.insert(QStringLiteral("width"), m_windowWidth);
        geometry.insert(QStringLiteral("height"), m_windowHeight);
        root.insert(QStringLiteral("window"), geometry);
    }
    if (m_sidebarWidth > 0)
        root.insert(QStringLiteral("sidebarWidth"), m_sidebarWidth);
    root.insert(QStringLiteral("textScale"), m_textScale);
    root.insert(QStringLiteral("showLineNumbersMarkdown"), m_showLineNumbersMarkdown);
    root.insert(QStringLiteral("showLineNumbersCode"), m_showLineNumbersCode);
    root.insert(QStringLiteral("markdownPreviewDefault"), m_markdownPreviewDefault);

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

void Settings::saveWindowGeometry(int x, int y, int width, int height)
{
    if (width < 480)
        width = 480;
    if (height < 320)
        height = 320;
    if (m_windowX == x && m_windowY == y && m_windowWidth == width && m_windowHeight == height)
        return;
    m_windowX = x;
    m_windowY = y;
    m_windowWidth = width;
    m_windowHeight = height;
    save();
    emit geometryChanged();
}

void Settings::saveSidebarWidth(int width)
{
    width = qBound(140, width, 800);
    if (m_sidebarWidth == width)
        return;
    m_sidebarWidth = width;
    save();
    emit sidebarWidthChanged();
}

void Settings::setTextScale(qreal scale)
{
    scale = qBound<qreal>(0.7, scale, 2.0);
    scale = qRound(scale * 100.0) / 100.0;
    if (qAbs(m_textScale - scale) < 0.001)
        return;
    m_textScale = scale;
    save();
    emit textScaleChanged();
}

void Settings::zoomIn()
{
    setTextScale(m_textScale + 0.1);
}

void Settings::zoomOut()
{
    setTextScale(m_textScale - 0.1);
}

void Settings::resetZoom()
{
    setTextScale(1.0);
}

void Settings::setShowLineNumbersMarkdown(bool enabled)
{
    if (m_showLineNumbersMarkdown == enabled)
        return;
    m_showLineNumbersMarkdown = enabled;
    save();
    emit showLineNumbersMarkdownChanged();
}

void Settings::setShowLineNumbersCode(bool enabled)
{
    if (m_showLineNumbersCode == enabled)
        return;
    m_showLineNumbersCode = enabled;
    save();
    emit showLineNumbersCodeChanged();
}

void Settings::setMarkdownPreviewDefault(bool enabled)
{
    if (m_markdownPreviewDefault == enabled)
        return;
    m_markdownPreviewDefault = enabled;
    save();
    emit markdownPreviewDefaultChanged();
}
