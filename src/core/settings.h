#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class Settings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList recentFolders READ recentFolders NOTIFY recentFoldersChanged)

public:
    static constexpr int MaxRecentFolders = 8;

    explicit Settings(const QString &filePath = QString(), QObject *parent = nullptr);

    QString filePath() const { return m_filePath; }
    QStringList recentFolders() const { return m_recentFolders; }

    Q_INVOKABLE bool addRecentFolder(const QString &folder);
    Q_INVOKABLE void removeRecentFolder(const QString &folder);
    Q_INVOKABLE void clearRecentFolders();

    bool save(QString *error = nullptr) const;

signals:
    void recentFoldersChanged();

private:
    void load();

    QString m_filePath;
    QStringList m_recentFolders;
};
