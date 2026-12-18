#include "vaultutils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QStringList>

#include <cerrno>
#include <cstring>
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

bool copyFileNoFollow(const QString &src, const QString &dst, QString *error)
{
    const QByteArray encodedSrc = QFile::encodeName(src);
    const int srcFd = ::open(encodedSrc.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (srcFd < 0) {
        setError(error, QStringLiteral("Cannot open source file: %1").arg(src));
        return false;
    }
    struct stat st{};
    if (::fstat(srcFd, &st) != 0 || !S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Source is not a regular file: %1").arg(src));
        ::close(srcFd);
        return false;
    }
    const QByteArray encodedDst = QFile::encodeName(dst);
    const int dstFd = ::open(encodedDst.constData(),
                             O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (dstFd < 0) {
        setError(error, QStringLiteral("Cannot create file: %1").arg(dst));
        ::close(srcFd);
        return false;
    }

    bool ok = true;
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
        ::unlink(encodedDst.constData());
        return false;
    }
    return true;
}

bool copyRecursive(const QString &src, const QString &dst, QString *error)
{
    struct stat st{};
    if (!lstatPath(src, &st)) {
        setError(error, QStringLiteral("Source does not exist: %1").arg(src));
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        setError(error, QStringLiteral("Copying symlinks is not allowed: %1").arg(src));
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        const QByteArray encodedDst = QFile::encodeName(dst);
        if (::mkdir(encodedDst.constData(), 0755) != 0) {
            setError(error, QStringLiteral("Cannot create directory: %1").arg(dst));
            return false;
        }
        const QFileInfoList children = QDir(src).entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
            QDir::Name);
        for (const QFileInfo &child : children) {
            if (!copyRecursive(child.absoluteFilePath(),
                               dst + QLatin1Char('/') + child.fileName(), error))
                return false;
        }
        return true;
    }
    if (!S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Unsupported file type: %1").arg(src));
        return false;
    }
    return copyFileNoFollow(src, dst, error);
}

bool removeRecursive(const QString &path, QString *error)
{
    struct stat st{};
    if (!lstatPath(path, &st)) {
        if (errno == ENOENT)
            return true;
        setError(error, errnoString());
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (::unlink(QFile::encodeName(path).constData()) != 0) {
            setError(error, QStringLiteral("Cannot remove: %1").arg(path));
            return false;
        }
        return true;
    }

    const QFileInfoList children = QDir(path).entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
        QDir::Name);
    for (const QFileInfo &child : children) {
        if (!removeRecursive(child.absoluteFilePath(), error))
            return false;
    }
    if (::rmdir(QFile::encodeName(path).constData()) != 0) {
        setError(error, QStringLiteral("Cannot remove directory: %1").arg(path));
        return false;
    }
    return true;
}

bool openDirectoryNoFollow(const QString &dirAbs, int *fd, QString *error)
{
    *fd = ::open(QFile::encodeName(dirAbs).constData(),
                 O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (*fd < 0) {
        setError(error, QStringLiteral("Cannot open directory: %1").arg(dirAbs));
        return false;
    }
    return true;
}

} // namespace

bool isBinaryName(const QString &name)
{
    static const QStringList extensions = {
        QStringLiteral("png"),   QStringLiteral("jpg"),    QStringLiteral("jpeg"),
        QStringLiteral("gif"),   QStringLiteral("webp"),   QStringLiteral("bmp"),
        QStringLiteral("tif"),   QStringLiteral("tiff"),   QStringLiteral("ico"),
        QStringLiteral("svg"),   QStringLiteral("avif"),   QStringLiteral("heic"),
        QStringLiteral("heif"),  QStringLiteral("psd"),    QStringLiteral("xcf"),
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
           || name == QStringLiteral(".mnemora");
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
    if (entryExists(dst)) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        return false;
    }
    if (!copyRecursive(src, dst, error)) {
        QString ignored;
        removeRecursive(dst, &ignored);
        return false;
    }
    return true;
}

bool removeEntry(const QString &path, QString *error)
{
    return removeRecursive(path, error);
}

bool moveEntry(const QString &src, const QString &dst, QString *error)
{
    if (entryExists(dst)) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        return false;
    }
    const QByteArray encodedSrc = QFile::encodeName(src);
    const QByteArray encodedDst = QFile::encodeName(dst);
    if (::syscall(SYS_renameat2, AT_FDCWD, encodedSrc.constData(),
                  AT_FDCWD, encodedDst.constData(), RENAME_NOREPLACE) == 0)
        return true;
    if (errno == EEXIST) {
        setError(error, QStringLiteral("Destination already exists: %1").arg(dst));
        return false;
    }
    if (errno != EXDEV && errno != ENOSYS && errno != EINVAL) {
        setError(error, errnoString());
        return false;
    }

    QString copyError;
    if (!copyRecursive(src, dst, &copyError)) {
        QString ignored;
        removeRecursive(dst, &ignored);
        setError(error, copyError);
        return false;
    }
    QString removeError;
    if (!removeRecursive(src, &removeError)) {
        setError(error, removeError);
        return false;
    }
    return true;
}

bool trashEntry(const QString &path, QString *error)
{
    if (qEnvironmentVariableIsSet("MNEMORA_TRASH_DISABLED")) {
        setError(error, QStringLiteral("Trash is disabled."));
        return false;
    }

    const QString gio = QStandardPaths::findExecutable(QStringLiteral("gio"));
    if (gio.isEmpty()) {
        setError(error, QStringLiteral("gio is not installed."));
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
    if (QDir::isAbsolutePath(cleaned))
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
    if (root.isEmpty()) {
        setError(error, QStringLiteral("Vault root is empty."));
        return {};
    }
    const QFileInfo rootInfo(root);
    const QString rootCanonical = rootInfo.canonicalFilePath();
    if (rootCanonical.isEmpty() || !rootInfo.isDir()) {
        setError(error, QStringLiteral("Vault root is not a directory."));
        return {};
    }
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
            const QString target = QFileInfo(next).canonicalFilePath();
            if (target.isEmpty() || !pathInside(target, rootCanonical)) {
                setError(error, QStringLiteral("Symlink escapes the vault root."));
                return {};
            }
            current = target;
        } else {
            current = next;
        }
        if (i + 1 < parts.size()) {
            struct stat dirStat{};
            if (::stat(QFile::encodeName(current).constData(), &dirStat) != 0
                || !S_ISDIR(dirStat.st_mode)) {
                setError(error, QStringLiteral("Path component is not a directory."));
                return {};
            }
        }
    }
    if (!pathInside(current, rootCanonical)) {
        setError(error, QStringLiteral("Path escapes the vault root."));
        return {};
    }
    return current;
}

QString resolveAbsoluteInsideRoot(const QString &root, const QString &absPath, bool allowMissing,
                                  QString *error)
{
    if (root.isEmpty() || absPath.isEmpty()) {
        setError(error, QStringLiteral("Invalid path."));
        return {};
    }
    const QFileInfo rootInfo(root);
    const QString rootCanonical = rootInfo.canonicalFilePath();
    if (rootCanonical.isEmpty()) {
        setError(error, QStringLiteral("Vault root is not available."));
        return {};
    }
    const QFileInfo info(absPath);
    QString clean = QDir::cleanPath(info.absoluteFilePath());
    if (!pathInside(clean, rootCanonical)) {
        const QString canonical = info.canonicalFilePath();
        if (canonical.isEmpty() || !pathInside(canonical, rootCanonical)) {
            setError(error, QStringLiteral("Path is outside the vault root."));
            return {};
        }
        clean = canonical;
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
    int dirFd = -1;
    if (!openDirectoryNoFollow(dirAbs, &dirFd, error))
        return false;
    const int fd = ::openat(dirFd, QFile::encodeName(name).constData(),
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
        ::unlinkat(dirFd, QFile::encodeName(name).constData(), 0);
    if (ok)
        fsyncFd(dirFd);
    ::close(dirFd);
    return ok;
}

bool replaceFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                         QString *error)
{
    if (!isValidName(name)) {
        setError(error, QStringLiteral("Invalid file name."));
        return false;
    }
    int dirFd = -1;
    if (!openDirectoryNoFollow(dirAbs, &dirFd, error))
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
    if (ok && ::renameat(dirFd, tempName.constData(), dirFd, QFile::encodeName(name).constData()) != 0) {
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
    int dirFd = -1;
    if (!openDirectoryNoFollow(dirAbs, &dirFd, error))
        return false;
    if (::mkdirat(dirFd, QFile::encodeName(name).constData(), 0755) != 0) {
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
    int dirFd = -1;
    if (!openDirectoryNoFollow(dirAbs, &dirFd, error))
        return false;
    const int fd = ::openat(dirFd, QFile::encodeName(name).constData(),
                            O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    ::close(dirFd);
    if (fd < 0) {
        if (errno != ENOENT)
            setError(error, errnoString());
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        setError(error, QStringLiteral("Not a regular file."));
        ::close(fd);
        return false;
    }
    if (st.st_size < 0 || (maxBytes > 0 && st.st_size > maxBytes)) {
        setError(error, QStringLiteral("File is too large."));
        ::close(fd);
        return false;
    }
    QByteArray data;
    data.reserve(static_cast<qsizetype>(st.st_size));
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            setError(error, errnoString());
            ::close(fd);
            return false;
        }
        if (count == 0)
            break;
        if (maxBytes > 0 && data.size() + count > maxBytes) {
            setError(error, QStringLiteral("File is too large."));
            ::close(fd);
            return false;
        }
        data.append(buffer, static_cast<qsizetype>(count));
    }
    ::close(fd);
    if (out)
        *out = data;
    return true;
}

} // namespace VaultUtils
