#include "fileio.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace FileIO {
namespace {

QString errnoString(int code = errno)
{
    return QString::fromLocal8Bit(std::strerror(code));
}

qint64 mtimeNs(const struct stat &st)
{
    return static_cast<qint64>(st.st_mtim.tv_sec) * 1000000000LL + static_cast<qint64>(st.st_mtim.tv_nsec);
}

bool statPath(const QString &path, struct stat *out)
{
    return ::stat(QFile::encodeName(path).constData(), out) == 0;
}

bool pathHasXattrs(const QString &path)
{
    const QByteArray encoded = QFile::encodeName(path);
    errno = 0;
    const ssize_t count = ::listxattr(encoded.constData(), nullptr, 0);
    return count > 0;
}

bool writeAll(int fd, const QByteArray &bytes)
{
    const char *data = bytes.constData();
    qsizetype remaining = bytes.size();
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

void fsyncDirectory(const QString &dir)
{
    const int fd = ::open(QFile::encodeName(dir).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return;
    ::fsync(fd);
    ::close(fd);
}

FileIdentity identityFromStat(const QString &requested, const QString &resolved,
                              const struct stat &st, const QByteArray &bytes)
{
    FileIdentity identity;
    identity.exists = true;
    identity.requestedPath = requested;
    identity.resolvedPath = resolved;
    identity.size = static_cast<qint64>(st.st_size);
    identity.mtimeNs = mtimeNs(st);
    identity.device = static_cast<quint64>(st.st_dev);
    identity.inode = static_cast<quint64>(st.st_ino);
    identity.sha256 = sha256(bytes);
    return identity;
}

} // namespace

QByteArray sha256(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

ReadResult readFile(const QString &path)
{
    ReadResult result;
    const QFileInfo info(path);
    result.identity.requestedPath = info.absoluteFilePath();

    if (!info.exists()) {
        result.status = ReadStatus::NotFound;
        result.error = QStringLiteral("File not found: %1").arg(path);
        return result;
    }
    if (info.isDir()) {
        result.status = ReadStatus::IoError;
        result.error = QStringLiteral("Path is a directory: %1").arg(path);
        return result;
    }

    const QString resolved = info.canonicalFilePath();
    if (resolved.isEmpty()) {
        result.status = ReadStatus::IoError;
        result.error = QStringLiteral("Cannot resolve file path: %1").arg(path);
        return result;
    }

    QFile file(resolved);
    if (!file.open(QIODevice::ReadOnly)) {
        result.status = ReadStatus::IoError;
        result.error = file.errorString();
        return result;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        result.status = ReadStatus::IoError;
        result.error = file.errorString();
        return result;
    }

    struct stat st{};
    if (!statPath(resolved, &st)) {
        result.status = ReadStatus::IoError;
        result.error = errnoString();
        return result;
    }

    result.status = ReadStatus::Ok;
    result.bytes = bytes;
    result.identity = identityFromStat(result.identity.requestedPath, resolved, st, bytes);
    return result;
}

ExternalState checkExternal(const FileIdentity &snapshot)
{
    const QFileInfo requested(snapshot.requestedPath);
    if (!snapshot.exists) {
        if (requested.exists() || requested.isSymLink())
            return ExternalState::Changed;
        return ExternalState::Unchanged;
    }

    if (!requested.exists())
        return ExternalState::Deleted;

    const QString canonical = requested.canonicalFilePath();
    if (canonical.isEmpty() || canonical != snapshot.resolvedPath)
        return ExternalState::Changed;

    QFile file(snapshot.resolvedPath);
    if (!file.open(QIODevice::ReadOnly))
        return ExternalState::Deleted;
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return ExternalState::Changed;
    return sha256(bytes) == snapshot.sha256 ? ExternalState::Unchanged : ExternalState::Changed;
}

SaveResult saveFile(const QString &path, const FileIdentity &expected,
                    const QByteArray &bytes, const SaveOptions &options)
{
    SaveResult result;
    const QString requested = QFileInfo(path).absoluteFilePath();

    if (expected.exists) {
        const ExternalState external = checkExternal(expected);
        if (external != ExternalState::Unchanged && !options.forceOverwrite) {
            result.status = SaveStatus::Conflict;
            result.error = external == ExternalState::Deleted
                               ? QStringLiteral("File was deleted outside Mnemora.")
                               : QStringLiteral("File changed outside Mnemora.");
            return result;
        }
    } else {
        const QFileInfo current(requested);
        if ((current.exists() || current.isSymLink()) && !options.forceOverwrite) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("A file appeared at the target path.");
            return result;
        }
    }

    QFileInfo requestedInfo(requested);
    QString targetPath;
    if (requestedInfo.exists()) {
        targetPath = requestedInfo.canonicalFilePath();
        if (targetPath.isEmpty()) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Cannot resolve symlink target for: %1").arg(requested);
            return result;
        }
    } else {
        if (requestedInfo.isSymLink()) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Target symlink is broken: %1").arg(requested);
            return result;
        }
        targetPath = requested;
    }

    struct stat existingStat{};
    const bool targetExists = statPath(targetPath, &existingStat);
    bool needsInPlace = false;
    if (targetExists) {
        const bool hardlinks = existingStat.st_nlink > 1;
        const bool otherOwner = existingStat.st_uid != ::geteuid();
        const bool otherGroup = existingStat.st_gid != ::getegid();
        const bool specialBits = (existingStat.st_mode & (S_ISUID | S_ISGID | S_ISVTX)) != 0;
        const bool xattrs = pathHasXattrs(targetPath);
        needsInPlace = hardlinks || otherOwner || otherGroup || specialBits || xattrs;
    }

    if (needsInPlace && !options.allowInPlace) {
        result.status = SaveStatus::NeedsInPlace;
        result.error = QStringLiteral("Atomic replace would lose file metadata; in-place write needs confirmation.");
        return result;
    }

    QString writeError;
    if (needsInPlace) {
        const QByteArray encoded = QFile::encodeName(targetPath);
        const int fd = ::open(encoded.constData(), O_WRONLY | O_TRUNC | O_CLOEXEC);
        if (fd < 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        if (!writeAll(fd, bytes) || ::fsync(fd) != 0) {
            writeError = errnoString();
            ::close(fd);
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }
        ::close(fd);
    } else {
        const QFileInfo targetInfo(targetPath);
        const QString dir = targetInfo.absolutePath();
        if (!QDir().mkpath(dir)) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Cannot create directory: %1").arg(dir);
            return result;
        }

        QByteArray tempTemplate = QFile::encodeName(dir + QStringLiteral("/.mnemora-XXXXXX"));
        const int fd = ::mkstemp(tempTemplate.data());
        if (fd < 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        const QString tempPath = QFile::decodeName(tempTemplate);
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);

        mode_t mode = 0;
        if (targetExists) {
            mode = existingStat.st_mode & 07777;
        } else {
            const mode_t mask = ::umask(0);
            ::umask(mask);
            mode = static_cast<mode_t>(0666 & ~mask);
        }
        if (::fchmod(fd, mode) != 0) {
            writeError = errnoString();
            ::close(fd);
            ::unlink(tempTemplate.constData());
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }

        if (!writeAll(fd, bytes) || ::fsync(fd) != 0) {
            writeError = errnoString();
            ::close(fd);
            ::unlink(tempTemplate.constData());
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }
        if (::close(fd) != 0) {
            writeError = errnoString();
            ::unlink(tempTemplate.constData());
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }

        if (::rename(tempTemplate.constData(), QFile::encodeName(targetPath).constData()) != 0) {
            writeError = errnoString();
            ::unlink(tempTemplate.constData());
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }
        fsyncDirectory(dir);
    }

    struct stat newStat{};
    if (!statPath(targetPath, &newStat)) {
        result.status = SaveStatus::IoError;
        result.error = errnoString();
        return result;
    }

    result.status = SaveStatus::Ok;
    result.identity = identityFromStat(requested, targetPath, newStat, bytes);
    return result;
}

} // namespace FileIO
