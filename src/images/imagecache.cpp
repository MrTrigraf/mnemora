#include "imagecache.h"
#include "imageutils.h"
#include "../vault/vaultutils.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QRunnable>
#include <QThreadPool>
#include <cstdint>
#include <functional>

namespace ImageUtils {

QString ImageRequest::vaultKey(const QString &relPath)
{
    return QStringLiteral("vault:") + relPath;
}

QString ImageRequest::fileKey(const QString &absPath)
{
    return QStringLiteral("file:") + absPath;
}

QString ImageRequest::dataKey(const QString &notePath, int start, int length, quint64 hash)
{
    return QStringLiteral("data:") + notePath + QLatin1Char(':') + QString::number(start)
           + QLatin1Char(':') + QString::number(length) + QLatin1Char(':')
           + QString::number(hash, 16);
}

ImageCache::ImageCache(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(15000);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this,
            [this](const QString &path) {
                if (!m_root.isEmpty() && path.startsWith(m_root + QLatin1Char('/'))) {
                    const QString rel = path.mid(m_root.size() + 1);
                    invalidatePath(rel);
                }
                invalidatePath(path);
            });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString &dir) {
                invalidateDirectory(dir);
            });
}

bool ImageCache::hasKey(const QString &key) const
{
    return m_entries.contains(key);
}

ImageResult ImageCache::cachedResult(const QString &key) const
{
    ImageResult result;
    result.key = key;
    auto it = m_entries.constFind(key);
    if (it == m_entries.constEnd())
        return result;
    result.state = it->state;
    result.image = it->image;
    result.naturalSize = it->naturalSize;
    result.errorKey = it->errorKey;
    result.errorDetail = it->errorDetail;
    return result;
}

void ImageCache::armWatch(const QString &absPath)
{
    if (absPath.isEmpty() || !absPath.startsWith(QLatin1Char('/')))
        return;
    if (m_watcher.files().size() < 256 && !m_watcher.files().contains(absPath))
        m_watcher.addPath(absPath);
    const QString dir = QFileInfo(absPath).absolutePath();
    if (m_watcher.directories().size() < 64 && !m_watcher.directories().contains(dir))
        m_watcher.addPath(dir);
}

void ImageCache::removeEntry(const QString &key)
{
    auto it = m_entries.find(key);
    if (it == m_entries.end())
        return;
    cancelEntry(it.value());
    m_cacheBytes -= it->bytes;
    if (m_cacheBytes < 0)
        m_cacheBytes = 0;
    m_entries.erase(it);
}

ImageCache::~ImageCache()
{
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
        cancelEntry(it.value());
    m_pool.clear();
    m_pool.waitForDone();
}

void ImageCache::setVaultRoot(const QString &root)
{
    if (m_root == root)
        return;
    m_root = root;
    invalidateAll();
}

void ImageCache::cancelEntry(Entry &entry)
{
    if (entry.cancel)
        entry.cancel->store(true, std::memory_order_relaxed);
}

void ImageCache::touch(const QString &key)
{
    auto it = m_entries.find(key);
    if (it == m_entries.end())
        return;
    it->lastUse = ++m_useCounter;
}

void ImageCache::enforceLimit()
{
    constexpr int MaxEntries = 1024;
    while (m_cacheBytes > MaxCacheBytes || m_entries.size() > MaxEntries) {
        QString oldestKey;
        quint64 oldestUse = UINT64_MAX;
        for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
            if (it->state == ImageResult::State::Loading)
                continue;
            if (it->lastUse < oldestUse) {
                oldestUse = it->lastUse;
                oldestKey = it.key();
            }
        }
        if (oldestKey.isEmpty())
            break;
        auto it = m_entries.find(oldestKey);
        if (it == m_entries.end())
            break;
        m_cacheBytes -= it->bytes;
        if (m_cacheBytes < 0)
            m_cacheBytes = 0;
        m_entries.erase(it);
    }
}

ImageResult ImageCache::request(const ImageRequest &request)
{
    ImageResult result;
    ImageRequest req = request;
    if (req.key.isEmpty()) {
        switch (req.kind) {
        case ImageRequest::Kind::VaultFile:
            req.key = ImageRequest::vaultKey(req.relPath);
            break;
        case ImageRequest::Kind::SingleFile:
            req.key = ImageRequest::fileKey(req.absPath);
            break;
        case ImageRequest::Kind::DataUri:
            req.key = QStringLiteral("data:") + req.extension + QLatin1Char(':')
                      + QString::number(req.dataUri.size()) + QLatin1Char(':')
                      + QString::fromLatin1(QCryptographicHash::hash(
                            req.dataUri.toUtf8(), QCryptographicHash::Sha256).toHex());
            break;
        }
    }
    result.key = req.key;

    auto existing = m_entries.find(req.key);
    if (existing != m_entries.end()) {
        touch(req.key);
        result.state = existing->state;
        result.image = existing->image;
        result.naturalSize = existing->naturalSize;
        result.errorKey = existing->errorKey;
        result.errorDetail = existing->errorDetail;
        return result;
    }

    if (req.kind == ImageRequest::Kind::VaultFile)
        armWatch(m_root + QLatin1Char('/') + req.relPath);
    else if (req.kind == ImageRequest::Kind::SingleFile)
        armWatch(req.absPath);

    Entry entry;
    entry.state = ImageResult::State::Loading;
    entry.cancel = std::make_shared<std::atomic_bool>(false);
    entry.lastUse = ++m_useCounter;
    entry.dataUri = req.kind == ImageRequest::Kind::DataUri;
    const auto cancel = entry.cancel;
    m_entries.insert(req.key, entry);

    struct Job {
        ImageRequest req;
        QString root;
        std::shared_ptr<std::atomic_bool> cancel;
    };
    auto job = std::make_shared<Job>();
    job->req = req;
    job->root = m_root;
    job->cancel = cancel;

    QPointer<ImageCache> guard(this);
    auto task = [guard, job]() {
        if (job->cancel->load(std::memory_order_relaxed))
            return;
        ImageResult decoded;
        decoded.key = job->req.key;
        QByteArray bytes;
        QString extension;
        bool embedded = false;
        if (job->req.kind == ImageRequest::Kind::DataUri) {
            embedded = true;
            extension = job->req.extension;
            if (extension.isEmpty()) {
                QString mime, qtFormat;
                ImageUtils::parseDataUri(job->req.dataUri, &mime, &qtFormat, &extension, nullptr);
            }
            QString error;
            if (!ImageUtils::decodeDataUri(job->req.dataUri, &bytes, &error, job->cancel.get())) {
                if (job->cancel->load(std::memory_order_relaxed) || error == QStringLiteral("Cancelled."))
                    return;
                decoded.state = ImageResult::State::Error;
                decoded.errorKey = error.contains(QStringLiteral("too large"), Qt::CaseInsensitive)
                                       ? QStringLiteral("image.error.too_large_file")
                                       : error.contains(QStringLiteral("base64"), Qt::CaseInsensitive)
                                             ? QStringLiteral("image.error.invalid")
                                             : error.contains(QStringLiteral("MIME"), Qt::CaseInsensitive)
                                                   || error.contains(QStringLiteral("data URI"), Qt::CaseInsensitive)
                                                   ? QStringLiteral("image.error.unsupported")
                                                   : QStringLiteral("image.error.invalid");
                decoded.errorDetail = error;
            } else {
                ImageUtils::DecodeResult result = ImageUtils::decodeImage(
                    bytes, extension, embedded, job->cancel.get());
                if (result.ok) {
                    decoded.state = ImageResult::State::Ready;
                    decoded.image = result.image;
                    decoded.naturalSize = result.naturalSize;
                } else if (result.cancelled) {
                    return;
                } else {
                    decoded.state = ImageResult::State::Error;
                    decoded.errorKey = result.errorKey;
                    decoded.errorDetail = result.errorDetail;
                }
            }
        } else if (job->req.kind == ImageRequest::Kind::VaultFile) {
            QString error;
            const VaultUtils::RootReadStatus status = VaultUtils::readFileInsideRoot(
                job->root, job->req.relPath, ImageUtils::MaxImageFileBytes, &bytes, nullptr, &error);
            if (job->cancel->load(std::memory_order_relaxed))
                return;
            if (status != VaultUtils::RootReadStatus::Ok) {
                decoded.state = ImageResult::State::Error;
                if (status == VaultUtils::RootReadStatus::NotFound)
                    decoded.errorKey = QStringLiteral("image.error.not_found");
                else if (error.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive))
                    decoded.errorKey = QStringLiteral("image.error.security");
                else if (error.contains(QStringLiteral("too large"), Qt::CaseInsensitive))
                    decoded.errorKey = QStringLiteral("image.error.too_large_file");
                else
                    decoded.errorKey = QStringLiteral("image.error.invalid");
                decoded.errorDetail = error;
            } else {
                extension = ImageUtils::canonicalExtensionForName(job->req.relPath);
                if (extension.isEmpty()) {
                    decoded.state = ImageResult::State::Error;
                    decoded.errorKey = QStringLiteral("image.error.unsupported");
                } else {
                    ImageUtils::DecodeResult result = ImageUtils::decodeImage(
                        bytes, extension, false, job->cancel.get());
                    if (result.ok) {
                        decoded.state = ImageResult::State::Ready;
                        decoded.image = result.image;
                        decoded.naturalSize = result.naturalSize;
                    } else if (result.cancelled) {
                        return;
                    } else {
                        decoded.state = ImageResult::State::Error;
                        decoded.errorKey = result.errorKey;
                        decoded.errorDetail = result.errorDetail;
                    }
                }
            }
        } else {
            QString error;
            if (!VaultUtils::readAbsoluteNoFollow(job->req.absPath, ImageUtils::MaxImageFileBytes,
                                                  &bytes, &error)) {
                if (job->cancel->load(std::memory_order_relaxed))
                    return;
                decoded.state = ImageResult::State::Error;
                const bool exists = QFileInfo::exists(job->req.absPath);
                if (!exists)
                    decoded.errorKey = QStringLiteral("image.error.not_found");
                else if (error.contains(QStringLiteral("too large"), Qt::CaseInsensitive))
                    decoded.errorKey = QStringLiteral("image.error.too_large_file");
                else if (error.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive))
                    decoded.errorKey = QStringLiteral("image.error.security");
                else
                    decoded.errorKey = QStringLiteral("image.error.invalid");
                decoded.errorDetail = error;
            } else {
                extension = job->req.extension.isEmpty()
                                ? ImageUtils::canonicalExtensionForName(job->req.absPath)
                                : job->req.extension;
                if (extension.isEmpty()) {
                    decoded.state = ImageResult::State::Error;
                    decoded.errorKey = QStringLiteral("image.error.unsupported");
                } else {
                    ImageUtils::DecodeResult result = ImageUtils::decodeImage(
                        bytes, extension, false, job->cancel.get());
                    if (result.ok) {
                        decoded.state = ImageResult::State::Ready;
                        decoded.image = result.image;
                        decoded.naturalSize = result.naturalSize;
                    } else if (result.cancelled) {
                        return;
                    } else {
                        decoded.state = ImageResult::State::Error;
                        decoded.errorKey = result.errorKey;
                        decoded.errorDetail = result.errorDetail;
                    }
                }
            }
        }
        if (job->cancel->load(std::memory_order_relaxed))
            return;
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(),
                                  [guard, key = job->req.key, cancel = job->cancel,
                                   decoded]() {
                                      if (guard)
                                          guard->applyResult(key, cancel, decoded);
                                  },
                                  Qt::QueuedConnection);
    };
    struct Runnable : QRunnable {
        std::function<void()> fn;
        void run() override { fn(); }
    };
    auto *runnable = new Runnable;
    runnable->fn = std::move(task);
    m_pool.start(runnable);

    result.state = ImageResult::State::Loading;
    return result;
}

void ImageCache::applyResult(const QString &key, const std::shared_ptr<std::atomic_bool> &cancel,
                             const ImageResult &result)
{
    auto it = m_entries.find(key);
    if (it == m_entries.end() || it->cancel.get() != cancel.get())
        return;
    if (cancel->load(std::memory_order_relaxed))
        return;
    m_cacheBytes -= it->bytes;
    if (m_cacheBytes < 0)
        m_cacheBytes = 0;
    it->bytes = 0;
    it->state = result.state;
    it->image = result.image;
    it->naturalSize = result.naturalSize;
    it->errorKey = result.errorKey;
    it->errorDetail = result.errorDetail;
    if (result.state == ImageResult::State::Ready)
        it->bytes = result.image.sizeInBytes();
    it->lastUse = ++m_useCounter;
    m_cacheBytes += it->bytes;
    ++m_revision;
    enforceLimit();
    emit changed();
}

void ImageCache::invalidateAll()
{
    const QStringList files = m_watcher.files();
    if (!files.isEmpty())
        m_watcher.removePaths(files);
    const QStringList dirs = m_watcher.directories();
    if (!dirs.isEmpty())
        m_watcher.removePaths(dirs);
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
        cancelEntry(it.value());
    m_pool.clear();
    m_entries.clear();
    m_cacheBytes = 0;
    ++m_revision;
    emit changed();
}

void ImageCache::invalidateDirectory(const QString &dir)
{
    if (dir.isEmpty())
        return;
    const QString cleanDir = QDir::cleanPath(dir);
    QStringList remove;
    for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it->dataUri)
            continue;
        const QString &key = it.key();
        QString abs;
        if (key.startsWith(QStringLiteral("vault:")) && !m_root.isEmpty())
            abs = m_root + QLatin1Char('/') + key.mid(6);
        else if (key.startsWith(QStringLiteral("file:")))
            abs = key.mid(5);
        if (abs.isEmpty())
            continue;
        if (QDir::cleanPath(QFileInfo(abs).absolutePath()) == cleanDir)
            remove.append(key);
    }
    if (remove.isEmpty())
        return;
    for (const QString &key : remove)
        removeEntry(key);
    ++m_revision;
    emit changed();
}

void ImageCache::invalidatePath(const QString &keyOrRelPath)
{
    if (keyOrRelPath.isEmpty())
        return;
    QStringList remove;
    for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        const QString &key = it.key();
        if (key == keyOrRelPath || key == ImageRequest::vaultKey(keyOrRelPath)
            || key == ImageRequest::fileKey(keyOrRelPath)) {
            remove.append(key);
        }
    }
    if (remove.isEmpty())
        return;
    for (const QString &key : remove)
        removeEntry(key);
    ++m_revision;
    emit changed();
}

void ImageCache::invalidatePrefix(const QString &prefix)
{
    if (prefix.isEmpty())
        return;
    const QString vaultPrefix = ImageRequest::vaultKey(prefix);
    const QString vaultSlash = vaultPrefix + QLatin1Char('/');
    const QString filePrefix = ImageRequest::fileKey(prefix);
    const QString fileSlash = filePrefix + QLatin1Char('/');
    QStringList remove;
    for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        const QString &key = it.key();
        if (key.startsWith(vaultSlash) || key.startsWith(fileSlash) || key == vaultPrefix
            || key == filePrefix || key.startsWith(prefix))
            remove.append(key);
    }
    if (remove.isEmpty())
        return;
    for (const QString &key : remove) {
        auto it = m_entries.find(key);
        if (it == m_entries.end())
            continue;
        cancelEntry(it.value());
        m_cacheBytes -= it->bytes;
        if (m_cacheBytes < 0)
            m_cacheBytes = 0;
        m_entries.erase(it);
    }
    ++m_revision;
    emit changed();
}

void ImageCache::invalidateDataUris()
{
    QStringList remove;
    for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it->dataUri)
            remove.append(it.key());
    }
    if (remove.isEmpty())
        return;
    for (const QString &key : remove) {
        auto it = m_entries.find(key);
        if (it == m_entries.end())
            continue;
        cancelEntry(it.value());
        m_cacheBytes -= it->bytes;
        if (m_cacheBytes < 0)
            m_cacheBytes = 0;
        m_entries.erase(it);
    }
    ++m_revision;
    emit changed();
}

qint64 ImageCache::cacheBytes() const
{
    return m_cacheBytes;
}

} // namespace ImageUtils
