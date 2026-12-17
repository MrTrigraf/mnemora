#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class Settings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList recentFolders READ recentFolders NOTIFY recentFoldersChanged)
    Q_PROPERTY(int windowX READ windowX NOTIFY geometryChanged)
    Q_PROPERTY(int windowY READ windowY NOTIFY geometryChanged)
    Q_PROPERTY(int windowWidth READ windowWidth NOTIFY geometryChanged)
    Q_PROPERTY(int windowHeight READ windowHeight NOTIFY geometryChanged)
    Q_PROPERTY(int sidebarWidth READ sidebarWidth NOTIFY sidebarWidthChanged)
    Q_PROPERTY(qreal textScale READ textScale NOTIFY textScaleChanged)
    Q_PROPERTY(bool showLineNumbersMarkdown READ showLineNumbersMarkdown NOTIFY showLineNumbersMarkdownChanged)
    Q_PROPERTY(bool showLineNumbersCode READ showLineNumbersCode NOTIFY showLineNumbersCodeChanged)
    Q_PROPERTY(bool markdownPreviewDefault READ markdownPreviewDefault NOTIFY markdownPreviewDefaultChanged)

public:
    static constexpr int MaxRecentFolders = 8;

    explicit Settings(const QString &filePath = QString(), QObject *parent = nullptr);

    QString filePath() const { return m_filePath; }
    QStringList recentFolders() const { return m_recentFolders; }
    int windowX() const { return m_windowX; }
    int windowY() const { return m_windowY; }
    int windowWidth() const { return m_windowWidth; }
    int windowHeight() const { return m_windowHeight; }
    int sidebarWidth() const { return m_sidebarWidth; }
    qreal textScale() const { return m_textScale; }
    bool showLineNumbersMarkdown() const { return m_showLineNumbersMarkdown; }
    bool showLineNumbersCode() const { return m_showLineNumbersCode; }
    bool markdownPreviewDefault() const { return m_markdownPreviewDefault; }

    Q_INVOKABLE bool addRecentFolder(const QString &folder);
    Q_INVOKABLE void removeRecentFolder(const QString &folder);
    Q_INVOKABLE void clearRecentFolders();
    Q_INVOKABLE void saveWindowGeometry(int x, int y, int width, int height);
    Q_INVOKABLE void saveSidebarWidth(int width);
    Q_INVOKABLE void setTextScale(qreal scale);
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void resetZoom();
    Q_INVOKABLE void setShowLineNumbersMarkdown(bool enabled);
    Q_INVOKABLE void setShowLineNumbersCode(bool enabled);
    Q_INVOKABLE void setMarkdownPreviewDefault(bool enabled);

    bool save(QString *error = nullptr) const;

signals:
    void recentFoldersChanged();
    void geometryChanged();
    void sidebarWidthChanged();
    void textScaleChanged();
    void showLineNumbersMarkdownChanged();
    void showLineNumbersCodeChanged();
    void markdownPreviewDefaultChanged();

private:
    void load();

    QString m_filePath;
    QStringList m_recentFolders;
    int m_windowX = 0;
    int m_windowY = 0;
    int m_windowWidth = 0;
    int m_windowHeight = 0;
    int m_sidebarWidth = 0;
    qreal m_textScale = 1.0;
    bool m_showLineNumbersMarkdown = true;
    bool m_showLineNumbersCode = true;
    bool m_markdownPreviewDefault = true;
};
