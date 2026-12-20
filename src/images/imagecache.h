#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace ImageUtils {

struct ImageRequest {
    enum class Kind { VaultFile, SingleFile, DataUri };
    Kind kind = Kind::VaultFile;
    QString key;
    QString relPath;
    QString absPath;
    QString dataUri;
    QString extension;

    static QString vaultKey(const QString &relPath);
    static QString fileKey(const QString &absPath);
    static QString dataKey(const QString &notePath, int start, int length, quint64 hash);
};

struct ImageResult {
    enum class State { Loading, Ready, Error };
    State state = State::Loading;
    QString key;
    QImage image;
    QSize naturalSize;
    QString errorKey;
    QString errorDetail;
};

class ImageCache : public QObject {
    Q_OBJECT

public:
    explicit ImageCache(QObject *parent = nullptr);
    ~ImageCache() override;

    void setVaultRoot(const QString &root);
    QString vaultRoot() const { return m_root; }

    ImageResult request(const ImageRequest &request);
    bool hasKey(const QString &key) const;
    ImageResult cachedResult(const QString &key) const;
    void invalidateAll();
    void invalidatePath(const QString &keyOrRelPath);
    void invalidatePrefix(const QString &prefix);
    void invalidateDataUris();

    qint64 cacheBytes() const;
    int revision() const { return m_revision; }

signals:
    void changed();

private:
    struct Entry {
        ImageResult::State state = ImageResult::State::Loading;
        QImage image;
        QSize naturalSize;
        QString errorKey;
        QString errorDetail;
        std::shared_ptr<std::atomic_bool> cancel;
        quint64 lastUse = 0;
        qint64 bytes = 0;
        bool dataUri = false;
    };

    void applyResult(const QString &key, const std::shared_ptr<std::atomic_bool> &cancel,
                     const ImageResult &result);
    void touch(const QString &key);
    void enforceLimit();
    void cancelEntry(Entry &entry);
    void armWatch(const QString &absPath);
    void removeEntry(const QString &key);
    void invalidateDirectory(const QString &dir);

    QString m_root;
    QFileSystemWatcher m_watcher;
    QHash<QString, Entry> m_entries;
    QThreadPool m_pool;
    quint64 m_useCounter = 0;
    int m_revision = 0;
    qint64 m_cacheBytes = 0;
};

} // namespace ImageUtils
