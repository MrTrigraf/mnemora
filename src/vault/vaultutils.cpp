#include "vaultutils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QStringList>

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1 << 0)
#endif

namespace VaultUtils {
namespace {

QString errnoString(int code = errno)
{
    return QString::fromLocal8Bit(std::strerror(code));
}

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString splitBase(const QString &name, bool isDir, QString *extension)
{
    extension->clear();
    if (isDir)
        return name;
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0)
        return name;
    *extension = name.mid(dot);
    return name.left(dot);
}

bool writeAll(int fd, const char *data, qsizetype size)
{
    qsizetype remaining = size;
    while (remaining > 0) {
        const ssize_t written = ::write(fd, data, static_cast<size_t>(remaining));
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (written == 0) {
            errno = EIO;
            return false;
        }
        data += written;
        remaining -= written;
    }
    return true;
}

bool writeAll(int fd, const QByteArray &bytes)
{
    return writeAll(fd, bytes.constData(), bytes.size());
}

bool fsyncFd(int fd)
{
    while (::fsync(fd) != 0) {
        if (errno != EINTR)
            return false;
    }
    return true;
}

bool splitAbsoluteParent(const QString &path, QString *parentDir, QByteArray *name,
                         QString *error)
{
    const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (clean.isEmpty() || clean == QStringLiteral("/")) {
        setError(error, QStringLiteral("Invalid path: %1").arg(path));
        return false;
    }
    const int slash = clean.lastIndexOf(QLatin1Char('/'));
    const QString parent = slash <= 0 ? QStringLiteral("/") : clean.left(slash);
    const QString base = clean.mid(slash + 1);
    if (base.isEmpty() || base == QStringLiteral(".") || base == QStringLiteral("..")
        || base.contains(QChar(0))) {
        setError(error, QStringLiteral("Invalid path: %1").arg(path));
        return false;
    }
    if (parentDir)
        *parentDir = parent;
    if (name)
        *name = QFile::encodeName(base);
    return true;
}

bool splitRelative(const QString &rel, QString *dirRel, QByteArray *name, QString *error)
{
    bool ok = false;
    const QString clean = cleanRelPath(rel, &ok);
    if (!ok || clean.isEmpty()) {
        setError(error, QStringLiteral("Invalid relative path."));
        return false;
    }
    const int slash = clean.lastIndexOf(QLatin1Char('/'));
    const QString base = slash < 0 ? clean : clean.mid(slash + 1);
    if (base.isEmpty() || base == QStringLiteral(".") || base == QStringLiteral("..")
        || base.contains(QChar(0))) {
        setError(error, QStringLiteral("Invalid relative path."));
        return false;
    }
    if (dirRel)
        *dirRel = slash < 0 ? QString() : clean.left(slash);
    if (name)
        *name = QFile::encodeName(base);
    return true;
}

struct RootIdentity {
    quint64 device = 0;
    quint64 inode = 0;
};

QHash<QString, RootIdentity> &rootIdentities()
{
    static QHash<QString, RootIdentity> identities;
    return identities;
}

QMutex &rootMutex()
{
    static QMutex mutex;
    return mutex;
}

QString rootKey(const QString &root)
{
    return QDir::cleanPath(QFileInfo(root).absoluteFilePath());
}

QString trustedGioExecutable()
{
    static const QStringList candidates{
        QStringLiteral("/usr/bin/gio"),
        QStringLiteral("/bin/gio"),
        QStringLiteral("/usr/local/bin/gio")
    };
    for (const QString &candidate : candidates) {
        struct stat st{};
        if (::stat(QFile::encodeName(candidate).constData(), &st) != 0)
            continue;
        if (!S_ISREG(st.st_mode) || st.st_uid != 0
            || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            continue;
        }
        if (::access(QFile::encodeName(candidate).constData(), X_OK) != 0)
            continue;
        return candidate;
    }
    return {};
}

QString canonicalRoot(const QString &root, QString *error)
{
    if (root.isEmpty()) {
        setError(error, QStringLiteral("Vault root is empty."));
        return {};
    }
    struct stat st{};
    const QByteArray encoded = QFile::encodeName(root);
    if (::lstat(encoded.constData(), &st) != 0) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return {};
    }
    if (S_ISLNK(st.st_mode)) {
        setError(error, QStringLiteral("Vault root cannot be a symlink."));
        return {};
    }
    if (!S_ISDIR(st.st_mode)) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return {};
    }
    const QString key = rootKey(root);
    {
        QMutexLocker locker(&rootMutex());
        const auto it = rootIdentities().constFind(key);
        if (it != rootIdentities().constEnd()
            && (it->device != static_cast<quint64>(st.st_dev)
                || it->inode != static_cast<quint64>(st.st_ino))) {
            setError(error, QStringLiteral("Vault root was replaced."));
            return {};
        }
    }
    const QFileInfo rootInfo(root);
    const QString rootCanonical = rootInfo.canonicalFilePath();
    if (rootCanonical.isEmpty() || !rootInfo.isDir()) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return {};
    }
    return rootCanonical;
}

bool readAtFd(int fd, qint64 maxBytes, QByteArray *out, struct stat *statOut, QString *error)
{
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        setError(error, errnoString());
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Not a regular file."));
        return false;
    }
    if (maxBytes > 0 && st.st_size > maxBytes) {
        setError(error, QStringLiteral("File is too large."));
        return false;
    }
    QByteArray data;
    data.reserve(static_cast<qsizetype>(qMin<qint64>(st.st_size,
                                                     maxBytes > 0 ? maxBytes : st.st_size)));
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            setError(error, errnoString());
            return false;
        }
        if (count == 0)
            break;
        if (maxBytes > 0 && data.size() + count > maxBytes) {
            setError(error, QStringLiteral("File is too large."));
            return false;
        }
        data.append(buffer, static_cast<qsizetype>(count));
    }
    if (out)
        *out = data;
    if (statOut)
        *statOut = st;
    return true;
}

constexpr int MaxCopyDepth = 64;
constexpr int MaxCopyEntries = 100000;
constexpr qint64 MaxCopyBytes = 4LL * 1024 * 1024 * 1024;

bool copyFileAt(int srcDirFd, const QByteArray &srcName, int dstDirFd,
                const QByteArray &dstName, bool *created, QString *error,
                qint64 *copiedBytes = nullptr)
{
    const int srcFd = ::openat(srcDirFd, srcName.constData(),
                               O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (srcFd < 0) {
        setError(error, QStringLiteral("Cannot open source file: %1")
                            .arg(QString::fromLocal8Bit(srcName)));
        return false;
    }
    struct stat st{};
    if (::fstat(srcFd, &st) != 0 || !S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Source is not a regular file: %1")
                            .arg(QString::fromLocal8Bit(srcName)));
        ::close(srcFd);
        return false;
    }
    if (copiedBytes) {
        if (st.st_size < 0 || *copiedBytes > MaxCopyBytes - st.st_size) {
            setError(error, QStringLiteral("Copy size limit exceeded."));
            ::close(srcFd);
            return false;
        }
        *copiedBytes += st.st_size;
    }
    const int dstFd = ::openat(dstDirFd, dstName.constData(),
                               O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (dstFd < 0) {
        setError(error, QStringLiteral("Cannot create file: %1")
                            .arg(QString::fromLocal8Bit(dstName)));
        ::close(srcFd);
        return false;
    }
    if (created)
        *created = true;

    bool ok = true;
    if (::fchmod(dstFd, static_cast<mode_t>(st.st_mode & 0777)) != 0) {
        setError(error, errnoString());
        ok = false;
    }
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t count = ::read(srcFd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            setError(error, errnoString());
            ok = false;
            break;
        }
        if (count == 0)
            break;
        if (!writeAll(dstFd, buffer, static_cast<qsizetype>(count))) {
            setError(error, errnoString());
            ok = false;
            break;
        }
    }
    if (ok && !fsyncFd(dstFd)) {
        setError(error, errnoString());
        ok = false;
    }
    if (::close(dstFd) != 0 && ok) {
        setError(error, errnoString());
        ok = false;
    }
    ::close(srcFd);
    if (!ok) {
        ::unlinkat(dstDirFd, dstName.constData(), 0);
        if (created)
            *created = false;
        return false;
    }
    return true;
}

bool copyRecursiveAt(int srcDirFd, const QByteArray &srcName, int dstDirFd,
                     const QByteArray &dstName, bool *created, QString *error,
                     int depth = 0, int *entryCount = nullptr,
                     qint64 *copiedBytes = nullptr)
{
    if (depth > MaxCopyDepth || (entryCount && ++*entryCount > MaxCopyEntries)) {
        setError(error, QStringLiteral("Copy limit exceeded."));
        return false;
    }
    struct stat st{};
    if (::fstatat(srcDirFd, srcName.constData(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        setError(error, QStringLiteral("Source does not exist: %1")
                            .arg(QString::fromLocal8Bit(srcName)));
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        setError(error, QStringLiteral("Copying symlinks is not allowed: %1")
                            .arg(QString::fromLocal8Bit(srcName)));
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        if (::mkdirat(dstDirFd, dstName.constData(),
                      static_cast<mode_t>(st.st_mode & 0777)) != 0) {
            setError(error, QStringLiteral("Cannot create directory: %1")
                                .arg(QString::fromLocal8Bit(dstName)));
            return false;
        }
        if (created)
            *created = true;
        const int srcChildFd = ::openat(srcDirFd, srcName.constData(),
                                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (srcChildFd < 0) {
            setError(error, QStringLiteral("Cannot open source directory: %1")
                                .arg(QString::fromLocal8Bit(srcName)));
            return false;
        }
        const int dstChildFd = ::openat(dstDirFd, dstName.constData(),
                                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (dstChildFd < 0) {
            setError(error, QStringLiteral("Cannot open destination directory: %1")
                                .arg(QString::fromLocal8Bit(dstName)));
            ::close(srcChildFd);
            return false;
        }
        DIR *dir = ::fdopendir(srcChildFd);
        if (!dir) {
            setError(error, errnoString());
            ::close(srcChildFd);
            ::close(dstChildFd);
            return false;
        }
        bool ok = true;
        const int dirFd = ::dirfd(dir);
        for (;;) {
            errno = 0;
            struct dirent *child = ::readdir(dir);
            if (!child) {
                if (errno != 0) {
                    setError(error, errnoString());
                    ok = false;
                }
                break;
            }
            const QByteArray childName(child->d_name);
            if (childName == "." || childName == "..")
                continue;
            if (!copyRecursiveAt(dirFd, childName, dstChildFd, childName, nullptr, error,
                                 depth + 1, entryCount, copiedBytes)) {
                ok = false;
                break;
            }
        }
        ::closedir(dir);
        if (::fchmodat(dstDirFd, dstName.constData(),
                       static_cast<mode_t>(st.st_mode & 0777), 0) != 0) {
            if (ok)
                setError(error, errnoString());
            ok = false;
        }
        ::close(dstChildFd);
        return ok;
    }
    if (!S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Unsupported file type: %1")
                            .arg(QString::fromLocal8Bit(srcName)));
        return false;
    }
    return copyFileAt(srcDirFd, srcName, dstDirFd, dstName, created, error, copiedBytes);
}

bool removeRecursiveAt(int dirFd, const QByteArray &name, QString *error)
{
    struct stat st{};
    if (::fstatat(dirFd, name.constData(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT)
            return true;
        setError(error, errnoString());
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (::unlinkat(dirFd, name.constData(), 0) != 0) {
            if (errno == ENOENT)
                return true;
            setError(error, QStringLiteral("Cannot remove: %1")
                                .arg(QString::fromLocal8Bit(name)));
            return false;
        }
        return true;
    }

    const int childFd = ::openat(dirFd, name.constData(),
                                 O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (childFd < 0) {
        setError(error, QStringLiteral("Cannot open directory: %1")
                            .arg(QString::fromLocal8Bit(name)));
        return false;
    }
    DIR *dir = ::fdopendir(childFd);
    if (!dir) {
        setError(error, errnoString());
        ::close(childFd);
        return false;
    }
    bool ok = true;
    const int currentFd = ::dirfd(dir);
    for (;;) {
        errno = 0;
        struct dirent *child = ::readdir(dir);
        if (!child) {
            if (errno != 0) {
                setError(error, errnoString());
                ok = false;
            }
            break;
        }
        const QByteArray childName(child->d_name);
        if (childName == "." || childName == "..")
            continue;
        if (!removeRecursiveAt(currentFd, childName, error)) {
            ok = false;
            break;
        }
    }
    ::closedir(dir);
    if (!ok)
        return false;
    if (::unlinkat(dirFd, name.constData(), AT_REMOVEDIR) != 0) {
        setError(error, QStringLiteral("Cannot remove directory: %1")
                            .arg(QString::fromLocal8Bit(name)));
        return false;
    }
    return true;
}

} // namespace

QString canonicalRootPath(const QString &root, QString *error)
{
    return canonicalRoot(root, error);
}

bool rememberRootIdentity(const QString &root, QString *error)
{
    if (root.isEmpty()) {
        setError(error, QStringLiteral("Vault root is empty."));
        return false;
    }
    struct stat st{};
    const QByteArray encoded = QFile::encodeName(root);
    if (::lstat(encoded.constData(), &st) != 0) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        setError(error, QStringLiteral("Vault root cannot be a symlink."));
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return false;
    }
    const QString key = rootKey(root);
    QMutexLocker locker(&rootMutex());
    if (rootIdentities().size() > 64)
        rootIdentities().clear();
    RootIdentity identity;
    identity.device = static_cast<quint64>(st.st_dev);
    identity.inode = static_cast<quint64>(st.st_ino);
    rootIdentities().insert(key, identity);
    return true;
}

bool isBinaryName(const QString &name)
{
    static const QStringList extensions = {
        QStringLiteral("png"),   QStringLiteral("jpg"),    QStringLiteral("jpeg"),
        QStringLiteral("gif"),   QStringLiteral("webp"),   QStringLiteral("bmp"),
        QStringLiteral("tif"),   QStringLiteral("tiff"),   QStringLiteral("ico"),
        QStringLiteral("tga"),   QStringLiteral("svg"),    QStringLiteral("avif"),
        QStringLiteral("heic"),  QStringLiteral("heif"),   QStringLiteral("jxl"),
        QStringLiteral("icns"),  QStringLiteral("wbmp"),   QStringLiteral("pnm"),
        QStringLiteral("pbm"),   QStringLiteral("pgm"),    QStringLiteral("ppm"),
        QStringLiteral("xbm"),   QStringLiteral("xpm"),    QStringLiteral("psd"),
        QStringLiteral("xcf"),
        QStringLiteral("mp3"),   QStringLiteral("wav"),    QStringLiteral("ogg"),
        QStringLiteral("oga"),   QStringLiteral("flac"),   QStringLiteral("m4a"),
        QStringLiteral("aac"),   QStringLiteral("opus"),   QStringLiteral("wma"),
        QStringLiteral("mid"),   QStringLiteral("midi"),   QStringLiteral("mp4"),
        QStringLiteral("mkv"),   QStringLiteral("avi"),    QStringLiteral("mov"),
        QStringLiteral("webm"),  QStringLiteral("m4v"),    QStringLiteral("mpg"),
        QStringLiteral("mpeg"),  QStringLiteral("flv"),    QStringLiteral("wmv"),
        QStringLiteral("3gp"),   QStringLiteral("ogv"),    QStringLiteral("pdf"),
        QStringLiteral("zip"),   QStringLiteral("tar"),    QStringLiteral("gz"),
        QStringLiteral("tgz"),   QStringLiteral("bz2"),    QStringLiteral("tbz2"),
        QStringLiteral("xz"),    QStringLiteral("txz"),    QStringLiteral("7z"),
        QStringLiteral("rar"),   QStringLiteral("zst"),    QStringLiteral("lz4"),
        QStringLiteral("cab"),   QStringLiteral("iso"),    QStringLiteral("dmg"),
        QStringLiteral("ttf"),   QStringLiteral("otf"),    QStringLiteral("woff"),
        QStringLiteral("woff2"), QStringLiteral("eot"),    QStringLiteral("exe"),
        QStringLiteral("dll"),   QStringLiteral("so"),     QStringLiteral("dylib"),
        QStringLiteral("o"),     QStringLiteral("a"),      QStringLiteral("obj"),
        QStringLiteral("class"), QStringLiteral("jar"),    QStringLiteral("war"),
        QStringLiteral("pyc"),   QStringLiteral("pyo"),    QStringLiteral("wasm"),
        QStringLiteral("bin"),   QStringLiteral("dat"),    QStringLiteral("db"),
        QStringLiteral("sqlite"), QStringLiteral("sqlite3"), QStringLiteral("img")
    };
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot + 1 >= name.size())
        return false;
    return extensions.contains(name.mid(dot + 1).toLower());
}

bool isAlwaysHiddenName(const QString &name)
{
    return name == QStringLiteral(".git") || name == QStringLiteral(".obsidian")
           || name == QStringLiteral(".mnemora")
           || name.startsWith(QStringLiteral(".mnemora-tmp-"));
}

bool isValidName(const QString &name)
{
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral(".."))
        return false;
    if (isAlwaysHiddenName(name))
        return false;
    if (name.contains(QLatin1Char('/')) || name.contains(QChar(0)))
        return false;
    return name == name.trimmed();
}

bool lstatPath(const QString &path, struct stat *out)
{
    if (path.isEmpty() || !out)
        return false;
    return ::lstat(QFile::encodeName(path).constData(), out) == 0;
}

bool entryExists(const QString &path)
{
    struct stat st{};
    return lstatPath(path, &st);
}

int openDirectoryFd(const QString &dirAbs, QString *error, int *errnoOut)
{
    if (errnoOut)
        *errnoOut = 0;
    if (dirAbs.isEmpty() || !dirAbs.startsWith(QLatin1Char('/'))) {
        setError(error, QStringLiteral("Invalid directory path."));
        if (errnoOut)
            *errnoOut = EINVAL;
        return -1;
    }
    const QString clean = QDir::cleanPath(dirAbs);
    int current = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (current < 0) {
        const int code = errno;
        setError(error, errnoString(code));
        if (errnoOut)
            *errnoOut = code;
        return -1;
    }
    const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QByteArray encoded = QFile::encodeName(part);
        const int next = ::openat(current, encoded.constData(),
                                  O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) {
            int code = errno;
            if (code == ELOOP || code == ENOTDIR) {
                struct stat linkSt{};
                if (::fstatat(current, encoded.constData(), &linkSt,
                              AT_SYMLINK_NOFOLLOW) == 0
                    && S_ISLNK(linkSt.st_mode)) {
                    code = ELOOP;
                }
            }
            if (code == ELOOP)
                setError(error, QStringLiteral("Symlink path components are not allowed."));
            else
                setError(error, errnoString(code));
            if (errnoOut)
                *errnoOut = code;
            ::close(current);
            return -1;
        }
        ::close(current);
        current = next;
    }
    return current;
}

bool ensureDirectoryNoFollow(const QString &dirAbs, QString *error)
{
    if (dirAbs.isEmpty() || !dirAbs.startsWith(QLatin1Char('/'))) {
        setError(error, QStringLiteral("Invalid directory path."));
        return false;
    }
    const QString clean = QDir::cleanPath(dirAbs);
    int current = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (current < 0) {
        setError(error, errnoString());
        return false;
    }
    const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QByteArray encoded = QFile::encodeName(part);
        int next = ::openat(current, encoded.constData(),
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0 && errno == ENOENT) {
            if (::mkdirat(current, encoded.constData(), 0755) != 0 && errno != EEXIST) {
                const int code = errno;
                setError(error, errnoString(code));
                ::close(current);
                return false;
            }
            next = ::openat(current, encoded.constData(),
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        }
        if (next < 0) {
            const int code = errno;
            if (code == ELOOP)
                setError(error, QStringLiteral("Symlink path components are not allowed."));
            else
                setError(error, errnoString(code));
            ::close(current);
            return false;
        }
        ::close(current);
        current = next;
    }
    ::close(current);
    return true;
}

RootReadStatus readFileInsideRoot(const QString &root, const QString &rel, qint64 maxBytes,
                                  QByteArray *out, struct stat *statOut, QString *error)
{
    if (out)
        out->clear();
    const QString rootCanonical = canonicalRoot(root, error);
    if (rootCanonical.isEmpty())
        return RootReadStatus::Error;
    QString dirRel;
    QByteArray name;
    if (!splitRelative(rel, &dirRel, &name, error))
        return RootReadStatus::Error;
    const QString parentAbs = dirRel.isEmpty() ? rootCanonical
                                               : rootCanonical + QLatin1Char('/') + dirRel;
    int err = 0;
    const int parentFd = openDirectoryFd(parentAbs, error, &err);
    if (parentFd < 0)
        return (err == ENOENT || err == ENOTDIR) ? RootReadStatus::NotFound
                                                 : RootReadStatus::Error;
    const int fd = ::openat(parentFd, name.constData(),
                            O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    const int openErr = errno;
    ::close(parentFd);
    if (fd < 0) {
        if (openErr == ENOENT || openErr == ENOTDIR)
            return RootReadStatus::NotFound;
        if (openErr == ELOOP)
            setError(error, QStringLiteral("Symlink path components are not allowed."));
        else
            setError(error, errnoString(openErr));
        return RootReadStatus::Error;
    }
    const bool ok = readAtFd(fd, maxBytes, out, statOut, error);
    ::close(fd);
    return ok ? RootReadStatus::Ok : RootReadStatus::Error;
}

bool lstatInsideRoot(const QString &root, const QString &rel, struct stat *out,
                     bool *exists, QString *error)
{
    if (exists)
        *exists = false;
    const QString rootCanonical = canonicalRoot(root, error);
    if (rootCanonical.isEmpty())
        return false;
    QString dirRel;
    QByteArray name;
    if (!splitRelative(rel, &dirRel, &name, error))
        return false;
    const QString parentAbs = dirRel.isEmpty() ? rootCanonical
                                               : rootCanonical + QLatin1Char('/') + dirRel;
    int err = 0;
    const int parentFd = openDirectoryFd(parentAbs, error, &err);
    if (parentFd < 0) {
        if (err == ENOENT || err == ENOTDIR) {
            if (error)
                error->clear();
            return false;
        }
        return false;
    }
    struct stat st{};
    const int result = ::fstatat(parentFd, name.constData(), &st, AT_SYMLINK_NOFOLLOW);
    const int statErr = errno;
    ::close(parentFd);
    if (result != 0) {
        if (statErr == ENOENT || statErr == ENOTDIR) {
            if (error)
                error->clear();
            return false;
        }
        setError(error, errnoString(statErr));
        return false;
    }
    if (exists)
        *exists = true;
    if (out)
        *out = st;
    return true;
}

bool listDirectoryInsideRoot(const QString &root, const QString &relDir,
                             QVector<DirEntry> *entries, QString *error)
{
    if (entries)
        entries->clear();
    if (!entries) {
        setError(error, QStringLiteral("No output list."));
        return false;
    }
    const QString rootCanonical = canonicalRoot(root, error);
    if (rootCanonical.isEmpty())
        return false;
    bool ok = false;
    const QString clean = cleanRelPath(relDir, &ok);
    if (!ok) {
        setError(error, QStringLiteral("Invalid relative path."));
        return false;
    }
    const QString dirAbs = clean.isEmpty() ? rootCanonical
                                           : rootCanonical + QLatin1Char('/') + clean;
    const int fd = openDirectoryFd(dirAbs, error);
    if (fd < 0)
        return false;
    DIR *dir = ::fdopendir(fd);
    if (!dir) {
        setError(error, errnoString());
        ::close(fd);
        return false;
    }
    const int dirFd = ::dirfd(dir);
    for (;;) {
        errno = 0;
        struct dirent *child = ::readdir(dir);
        if (!child) {
            if (errno != 0) {
                setError(error, errnoString());
                ::closedir(dir);
                return false;
            }
            break;
        }
        const QByteArray rawName(child->d_name);
        if (rawName == "." || rawName == "..")
            continue;
        struct stat st{};
        if (::fstatat(dirFd, rawName.constData(), &st, AT_SYMLINK_NOFOLLOW) != 0)
            continue;
        DirEntry entry;
        entry.name = QFile::decodeName(rawName);
        entry.isDir = S_ISDIR(st.st_mode);
        entry.isRegular = S_ISREG(st.st_mode);
        entry.isSymlink = S_ISLNK(st.st_mode);
        entries->append(entry);
    }
    ::closedir(dir);
    return true;
}

QString suggestFreeName(const QString &dirPath, const QString &name)
{
    const QFileInfo info(name);
    QString extension;
    const QString base = splitBase(name, info.isDir(), &extension);
    for (int i = 2; i < 100000; ++i) {
        const QString candidate = QStringLiteral("%1 (%2)%3").arg(base).arg(i).arg(extension);
        if (!entryExists(dirPath + QLatin1Char('/') + candidate))
            return candidate;
    }
    return QStringLiteral("%1 (%2)%3").arg(base).arg(100000).arg(extension);
}

QString duplicateName(const QString &dirPath, const QString &name, bool isDir)
{
    QString extension;
    const QString base = splitBase(name, isDir, &extension);
    QString candidate = QStringLiteral("%1 copy%2").arg(base, extension);
    if (!entryExists(dirPath + QLatin1Char('/') + candidate))
        return candidate;
    for (int i = 2; i < 100000; ++i) {
        candidate = QStringLiteral("%1 copy %2%3").arg(base).arg(i).arg(extension);
        if (!entryExists(dirPath + QLatin1Char('/') + candidate))
            return candidate;
    }
    return QStringLiteral("%1 copy 100000%2").arg(base, extension);
}

bool copyEntry(const QString &src, const QString &dst, QString *error)
{
    QString parent;
    QByteArray name;
    if (!splitAbsoluteParent(src, &parent, &name, error))
        return false;
    const int srcParentFd = openDirectoryFd(parent, error);
    if (srcParentFd < 0)
        return false;

    QString dstParent;
    QByteArray dstName;
    if (!splitAbsoluteParent(dst, &dstParent, &dstName, error)) {
        ::close(srcParentFd);
        return false;
    }
    const int dstParentFd = openDirectoryFd(dstParent, error);
    if (dstParentFd < 0) {
        ::close(srcParentFd);
        return false;
    }

    struct stat dstSt{};
    if (::fstatat(dstParentFd, dstName.constData(), &dstSt, AT_SYMLINK_NOFOLLOW) == 0) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }

    bool created = false;
    int entryCount = 0;
    qint64 copiedBytes = 0;
    if (!copyRecursiveAt(srcParentFd, name, dstParentFd, dstName, &created, error,
                         0, &entryCount, &copiedBytes)) {
        if (created) {
            QString ignored;
            removeRecursiveAt(dstParentFd, dstName, &ignored);
        }
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }
    fsyncFd(dstParentFd);
    ::close(srcParentFd);
    ::close(dstParentFd);
    return true;
}

bool removeEntry(const QString &path, QString *error)
{
    QString parent;
    QByteArray name;
    if (!splitAbsoluteParent(path, &parent, &name, error))
        return false;
    const int parentFd = openDirectoryFd(parent, error);
    if (parentFd < 0)
        return false;
    const bool ok = removeRecursiveAt(parentFd, name, error);
    if (ok)
        fsyncFd(parentFd);
    ::close(parentFd);
    return ok;
}

bool moveEntry(const QString &src, const QString &dst, QString *error)
{
    QString srcParent;
    QByteArray srcName;
    if (!splitAbsoluteParent(src, &srcParent, &srcName, error))
        return false;
    QString dstParent;
    QByteArray dstName;
    if (!splitAbsoluteParent(dst, &dstParent, &dstName, error))
        return false;
    const int srcParentFd = openDirectoryFd(srcParent, error);
    if (srcParentFd < 0)
        return false;
    const int dstParentFd = openDirectoryFd(dstParent, error);
    if (dstParentFd < 0) {
        ::close(srcParentFd);
        return false;
    }

    struct stat srcSt{};
    if (::fstatat(srcParentFd, srcName.constData(), &srcSt, AT_SYMLINK_NOFOLLOW) != 0) {
        setError(error, QStringLiteral("Source does not exist: %1").arg(src));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }
    if (S_ISLNK(srcSt.st_mode)) {
        setError(error, QStringLiteral("Moving symlinks is not allowed: %1").arg(src));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }

    struct stat dstSt{};
    if (::fstatat(dstParentFd, dstName.constData(), &dstSt, AT_SYMLINK_NOFOLLOW) == 0) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }

    const long renameResult = ::syscall(SYS_renameat2, srcParentFd, srcName.constData(),
                                        dstParentFd, dstName.constData(), RENAME_NOREPLACE);
    if (renameResult == 0) {
        fsyncFd(dstParentFd);
        ::close(srcParentFd);
        ::close(dstParentFd);
        return true;
    }
    const int renameErr = errno;
    if (renameErr == EEXIST) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }
    if (renameErr != EXDEV && renameErr != ENOSYS && renameErr != EINVAL) {
        setError(error, errnoString(renameErr));
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }

    bool created = false;
    int entryCount = 0;
    qint64 copiedBytes = 0;
    if (!copyRecursiveAt(srcParentFd, srcName, dstParentFd, dstName, &created, error,
                         0, &entryCount, &copiedBytes)) {
        if (created) {
            QString ignored;
            removeRecursiveAt(dstParentFd, dstName, &ignored);
        }
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }
    QString removeError;
    if (!removeRecursiveAt(srcParentFd, srcName, &removeError)) {
        setError(error, removeError);
        ::close(srcParentFd);
        ::close(dstParentFd);
        return false;
    }
    fsyncFd(dstParentFd);
    ::close(srcParentFd);
    ::close(dstParentFd);
    return true;
}

bool trashEntry(const QString &path, QString *error)
{
    if (qEnvironmentVariableIsSet("MNEMORA_TRASH_DISABLED")) {
        setError(error, QStringLiteral("Trash is disabled."));
        return false;
    }

    const QString gio = trustedGioExecutable();
    if (gio.isEmpty()) {
        setError(error, QStringLiteral("Trusted gio is not installed."));
        return false;
    }

    QProcess process;
    process.start(gio, {QStringLiteral("trash"), path});
    if (!process.waitForStarted(3000)) {
        setError(error, process.errorString());
        return false;
    }
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(1000);
        setError(error, QStringLiteral("Trash operation timed out."));
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        setError(error, QString::fromLocal8Bit(process.readAllStandardError()).trimmed());
        return false;
    }
    if (entryExists(path)) {
        setError(error, QStringLiteral("File still exists after moving to trash."));
        return false;
    }
    return true;
}

QString cleanRelPath(const QString &rel, bool *ok)
{
    if (ok)
        *ok = false;
    if (rel.contains(QChar(0)))
        return {};
    QString cleaned = rel;
    if (cleaned.isEmpty()) {
        if (ok)
            *ok = true;
        return {};
    }
    if (cleaned == QStringLiteral(".")) {
        if (ok)
            *ok = true;
        return {};
    }
    if (cleaned.startsWith(QLatin1Char('/')))
        return {};
    cleaned = QDir::cleanPath(cleaned);
    if (cleaned == QStringLiteral("..") || cleaned.startsWith(QStringLiteral("../")))
        return {};
    if (cleaned == QStringLiteral("."))
        cleaned.clear();
    if (ok)
        *ok = true;
    return cleaned;
}

bool pathInside(const QString &path, const QString &root)
{
    if (path.isEmpty() || root.isEmpty())
        return false;
    if (path == root)
        return true;
    if (root == QStringLiteral("/"))
        return path.startsWith(root);
    return path.startsWith(root + QLatin1Char('/'));
}

QString resolveInsideRoot(const QString &root, const QString &rel, bool allowMissing,
                          QString *error)
{
    const QString rootCanonical = canonicalRoot(root, error);
    if (rootCanonical.isEmpty())
        return {};
    bool ok = false;
    const QString clean = cleanRelPath(rel, &ok);
    if (!ok) {
        setError(error, QStringLiteral("Invalid relative path."));
        return {};
    }
    if (clean.isEmpty())
        return rootCanonical;

    const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString current = rootCanonical;
    for (int i = 0; i < parts.size(); ++i) {
        const QString name = parts.at(i);
        const QString next = current + QLatin1Char('/') + name;
        struct stat st{};
        if (::lstat(QFile::encodeName(next).constData(), &st) != 0) {
            if (errno == ENOENT) {
                if (!allowMissing) {
                    setError(error, QStringLiteral("Path does not exist."));
                    return {};
                }
                QString result = next;
                for (int j = i + 1; j < parts.size(); ++j)
                    result += QLatin1Char('/') + parts.at(j);
                return result;
            }
            setError(error, errnoString());
            return {};
        }
        if (S_ISLNK(st.st_mode)) {
            setError(error, QStringLiteral("Symlink path components are not allowed."));
            return {};
        }
        if (i + 1 < parts.size() && !S_ISDIR(st.st_mode)) {
            setError(error, QStringLiteral("Path component is not a directory."));
            return {};
        }
        current = next;
    }
    return current;
}

QString resolveAbsoluteInsideRoot(const QString &root, const QString &absPath, bool allowMissing,
                                  QString *error)
{
    const QString rootCanonical = canonicalRoot(root, error);
    if (rootCanonical.isEmpty())
        return {};
    if (absPath.isEmpty()) {
        setError(error, QStringLiteral("Invalid path."));
        return {};
    }
    const QFileInfo info(absPath);
    const QString clean = QDir::cleanPath(info.absoluteFilePath());
    if (!pathInside(clean, rootCanonical)) {
        setError(error, QStringLiteral("Path is outside the vault root."));
        return {};
    }
    const QString rel = clean == rootCanonical ? QString() : clean.mid(rootCanonical.size() + 1);
    return resolveInsideRoot(rootCanonical, rel, allowMissing, error);
}

bool writeNewFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                          QString *error)
{
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid file name."));
        return false;
    }
    const int dirFd = openDirectoryFd(dirAbs, error);
    if (dirFd < 0)
        return false;
    const QByteArray encoded = QFile::encodeName(name);
    const int fd = ::openat(dirFd, encoded.constData(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) {
        setError(error, errnoString());
        ::close(dirFd);
        return false;
    }
    bool ok = writeAll(fd, bytes) && fsyncFd(fd);
    if (!ok)
        setError(error, errnoString());
    if (::close(fd) != 0 && ok) {
        setError(error, errnoString());
        ok = false;
    }
    if (!ok)
        ::unlinkat(dirFd, encoded.constData(), 0);
    if (ok)
        fsyncFd(dirFd);
    ::close(dirFd);
    return ok;
}

bool writeNewFileAtomicNoFollow(const QString &dirAbs, const QString &name,
                                const QByteArray &bytes, QString *error)
{
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid file name."));
        return false;
    }
    const int dirFd = openDirectoryFd(dirAbs, error);
    if (dirFd < 0)
        return false;

    const QByteArray encoded = QFile::encodeName(name);
    struct stat existing{};
    if (::fstatat(dirFd, encoded.constData(), &existing, AT_SYMLINK_NOFOLLOW) == 0) {
        setError(error, QStringLiteral("Destination already exists."));
        ::close(dirFd);
        errno = EEXIST;
        return false;
    }
    if (errno != ENOENT) {
        setError(error, errnoString());
        ::close(dirFd);
        return false;
    }

    QByteArray tempName;
    int fd = -1;
    for (int attempt = 0; attempt < 32; ++attempt) {
        tempName = QByteArray(".mnemora-tmp-")
                   + QByteArray::number(static_cast<qulonglong>(::getpid())) + QByteArray("-")
                   + QByteArray::number(QRandomGenerator::global()->generate64(), 16);
        fd = ::openat(dirFd, tempName.constData(),
                      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0)
            break;
        if (errno != EEXIST) {
            setError(error, errnoString());
            ::close(dirFd);
            return false;
        }
    }
    if (fd < 0) {
        setError(error, QStringLiteral("Cannot create temporary file."));
        ::close(dirFd);
        return false;
    }

    const mode_t mask = ::umask(0);
    ::umask(mask);
    const mode_t mode = static_cast<mode_t>(0666 & ~mask);
    bool ok = writeAll(fd, bytes) && fsyncFd(fd);
    if (ok && ::fchmod(fd, mode) != 0) {
        setError(error, errnoString());
        ok = false;
    }
    if (!ok && error && error->isEmpty())
        setError(error, errnoString());
    if (::close(fd) != 0 && ok) {
        setError(error, errnoString());
        ok = false;
    }
    if (!ok) {
        ::unlinkat(dirFd, tempName.constData(), 0);
        ::close(dirFd);
        return false;
    }

    long result = ::syscall(SYS_renameat2, dirFd, tempName.constData(), dirFd,
                            encoded.constData(), RENAME_NOREPLACE);
    if (result != 0) {
        const int code = errno;
        ::unlinkat(dirFd, tempName.constData(), 0);
        errno = code;
        if (code == EEXIST)
            setError(error, QStringLiteral("Destination already exists."));
        else
            setError(error, errnoString(code));
        ::close(dirFd);
        return false;
    }
    if (!fsyncFd(dirFd))
        setError(error, errnoString());
    ::close(dirFd);
    return true;
}

bool readAbsoluteNoFollow(const QString &path, qint64 maxBytes, QByteArray *out,
                          QString *error)
{
    if (out)
        out->clear();
    if (path.isEmpty() || !path.startsWith(QLatin1Char('/'))) {
        setError(error, QStringLiteral("Invalid absolute path."));
        return false;
    }
    QString parentDir;
    QByteArray name;
    if (!splitAbsoluteParent(path, &parentDir, &name, error))
        return false;
    const int parentFd = openDirectoryFd(parentDir, error);
    if (parentFd < 0)
        return false;
    const int fd = ::openat(parentFd, name.constData(),
                            O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    const int openErr = errno;
    ::close(parentFd);
    if (fd < 0) {
        setError(error, openErr == ELOOP
                            ? QStringLiteral("Symlink path components are not allowed.")
                            : errnoString(openErr));
        return false;
    }
    const bool ok = readAtFd(fd, maxBytes, out, nullptr, error);
    ::close(fd);
    return ok;
}

bool lstatAbsoluteNoFollow(const QString &path, struct stat *out, bool *exists,
                           QString *error)
{
    if (exists)
        *exists = false;
    if (path.isEmpty() || !path.startsWith(QLatin1Char('/'))) {
        setError(error, QStringLiteral("Invalid absolute path."));
        return false;
    }
    QString parentDir;
    QByteArray name;
    if (!splitAbsoluteParent(path, &parentDir, &name, error))
        return false;
    const int parentFd = openDirectoryFd(parentDir, error);
    if (parentFd < 0)
        return false;
    struct stat st{};
    const int result = ::fstatat(parentFd, name.constData(), &st, AT_SYMLINK_NOFOLLOW);
    const int statErr = errno;
    ::close(parentFd);
    if (result != 0) {
        if (statErr == ENOENT || statErr == ENOTDIR) {
            if (error)
                error->clear();
            return false;
        }
        setError(error, errnoString(statErr));
        return false;
    }
    if (exists)
        *exists = true;
    if (out)
        *out = st;
    return true;
}

bool replaceFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                         QString *error)
{
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid file name."));
        return false;
    }
    const int dirFd = openDirectoryFd(dirAbs, error);
    if (dirFd < 0)
        return false;

    QByteArray tempName;
    int fd = -1;
    for (int attempt = 0; attempt < 32; ++attempt) {
        tempName = QByteArray(".mnemora-tmp-")
                   + QByteArray::number(static_cast<qulonglong>(::getpid()))
                   + QByteArray("-")
                   + QByteArray::number(QRandomGenerator::global()->generate64(), 16);
        fd = ::openat(dirFd, tempName.constData(),
                      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0)
            break;
        if (errno != EEXIST) {
            setError(error, errnoString());
            ::close(dirFd);
            return false;
        }
    }
    if (fd < 0) {
        setError(error, QStringLiteral("Cannot create temporary file."));
        ::close(dirFd);
        return false;
    }

    bool ok = writeAll(fd, bytes) && fsyncFd(fd);
    if (!ok)
        setError(error, errnoString());
    if (::close(fd) != 0 && ok) {
        setError(error, errnoString());
        ok = false;
    }
    const QByteArray encoded = QFile::encodeName(name);
    if (ok && ::renameat(dirFd, tempName.constData(), dirFd, encoded.constData()) != 0) {
        setError(error, errnoString());
        ok = false;
    }
    if (!ok)
        ::unlinkat(dirFd, tempName.constData(), 0);
    if (ok)
        fsyncFd(dirFd);
    ::close(dirFd);
    return ok;
}

bool mkdirNoFollow(const QString &dirAbs, const QString &name, QString *error)
{
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid directory name."));
        return false;
    }
    const int dirFd = openDirectoryFd(dirAbs, error);
    if (dirFd < 0)
        return false;
    const QByteArray encoded = QFile::encodeName(name);
    if (::mkdirat(dirFd, encoded.constData(), 0755) != 0) {
        setError(error, errnoString());
        ::close(dirFd);
        return false;
    }
    fsyncFd(dirFd);
    ::close(dirFd);
    return true;
}

bool readFileNoFollow(const QString &dirAbs, const QString &name, qint64 maxBytes,
                      QByteArray *out, QString *error)
{
    if (out)
        out->clear();
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid file name."));
        return false;
    }
    const int dirFd = openDirectoryFd(dirAbs, error);
    if (dirFd < 0)
        return false;
    const QByteArray encoded = QFile::encodeName(name);
    const int fd = ::openat(dirFd, encoded.constData(),
                            O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    const int openErr = errno;
    ::close(dirFd);
    if (fd < 0) {
        if (openErr != ENOENT)
            setError(error, openErr == ELOOP ? QStringLiteral("Symlink path components are not allowed.")
                                             : errnoString(openErr));
        return false;
    }
    const bool ok = readAtFd(fd, maxBytes, out, nullptr, error);
    ::close(fd);
    return ok;
}

} // namespace VaultUtils
