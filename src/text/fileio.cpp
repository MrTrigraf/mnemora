#include "fileio.h"
#include "vaultutils.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <unistd.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1 << 0)
#endif

namespace FileIO {
namespace {

QString errnoString(int code = errno)
{
    return QString::fromLocal8Bit(std::strerror(code));
}

qint64 mtimeNs(const struct stat &st)
{
    return static_cast<qint64>(st.st_mtim.tv_sec) * 1000000000LL
           + static_cast<qint64>(st.st_mtim.tv_nsec);
}

bool statPath(const QString &path, struct stat *out)
{
    return ::stat(QFile::encodeName(path).constData(), out) == 0;
}

bool fdHasXattrs(int fd)
{
    errno = 0;
    const ssize_t count = ::flistxattr(fd, nullptr, 0);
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

bool fsyncFd(int fd)
{
    while (::fsync(fd) != 0) {
        if (errno != EINTR)
            return false;
    }
    return true;
}

void fsyncDirectory(const QString &dir)
{
    const int fd = ::open(QFile::encodeName(dir).constData(),
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return;
    ::fsync(fd);
    ::close(fd);
}

FileIdentity identityFromStat(const QString &requested, const QString &resolved,
                              const struct stat &st, const QByteArray &bytes,
                              const QString &vaultRoot = QString())
{
    FileIdentity identity;
    identity.exists = true;
    identity.requestedPath = requested;
    identity.resolvedPath = resolved;
    identity.vaultRoot = vaultRoot;
    identity.size = static_cast<qint64>(st.st_size);
    identity.mtimeNs = mtimeNs(st);
    identity.device = static_cast<quint64>(st.st_dev);
    identity.inode = static_cast<quint64>(st.st_ino);
    identity.sha256 = sha256(bytes);
    return identity;
}

bool readRegularBytes(const QString &path, qint64 maxBytes, QByteArray *out, QString *error)
{
    out->clear();
    const int fd = ::open(QFile::encodeName(path).constData(),
                          O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        if (error)
            *error = errnoString();
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        if (error)
            *error = errnoString();
        ::close(fd);
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        if (error)
            *error = QStringLiteral("Not a regular file: %1").arg(path);
        ::close(fd);
        return false;
    }
    if (maxBytes > 0 && st.st_size > maxBytes) {
        if (error)
            *error = QStringLiteral("File is too large: %1").arg(path);
        ::close(fd);
        return false;
    }
    QByteArray bytes;
    bytes.reserve(static_cast<qsizetype>(qMin<qint64>(st.st_size,
                                                      maxBytes > 0 ? maxBytes : st.st_size)));
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            if (error)
                *error = errnoString();
            ::close(fd);
            return false;
        }
        if (count == 0)
            break;
        if (maxBytes > 0 && bytes.size() + count > maxBytes) {
            if (error)
                *error = QStringLiteral("File is too large: %1").arg(path);
            ::close(fd);
            return false;
        }
        bytes.append(buffer, static_cast<qsizetype>(count));
    }
    if (::close(fd) != 0) {
        if (error)
            *error = errnoString();
        return false;
    }
    *out = bytes;
    return true;
}

bool readAllFd(int fd, qint64 maxBytes, QByteArray *out, QString *error)
{
    out->clear();
    if (::lseek(fd, 0, SEEK_SET) < 0) {
        if (error)
            *error = errnoString();
        return false;
    }
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            if (error)
                *error = errnoString();
            return false;
        }
        if (count == 0)
            break;
        if (maxBytes > 0 && out->size() + count > maxBytes) {
            if (error)
                *error = QStringLiteral("File is too large.");
            return false;
        }
        out->append(buffer, static_cast<qsizetype>(count));
    }
    return true;
}

struct FdGuard {
    int fd = -1;
    explicit FdGuard(int value = -1) : fd(value) {}
    ~FdGuard() { reset(); }
    FdGuard(const FdGuard &) = delete;
    FdGuard &operator=(const FdGuard &) = delete;
    void reset(int value = -1)
    {
        if (fd >= 0)
            ::close(fd);
        fd = value;
    }
};

QString cleanAbsolute(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QByteArray safeTempName()
{
    return QByteArray(".mnemora-tmp-")
           + QByteArray::number(static_cast<qulonglong>(::getpid())) + QByteArray("-")
           + QByteArray::number(static_cast<qulonglong>(QRandomGenerator::global()->generate64()), 16);
}

SaveResult saveFileInVault(const QString &requested, const FileIdentity &expected,
                           const QByteArray &bytes, const SaveOptions &options)
{
    SaveResult result;
    QString rootError;
    const QString rootCanonical = VaultUtils::canonicalRootPath(options.vaultRoot, &rootError);
    if (rootCanonical.isEmpty()) {
        result.status = SaveStatus::IoError;
        result.error = rootError.isEmpty() ? QStringLiteral("Vault root is not a directory.")
                                           : rootError;
        return result;
    }
    QString vaultError;
    const QString target = VaultUtils::resolveAbsoluteInsideRoot(
        rootCanonical, requested, true, &vaultError);
    if (target.isEmpty()) {
        result.status = SaveStatus::IoError;
        result.error = vaultError;
        return result;
    }
    const int slash = target.lastIndexOf(QLatin1Char('/'));
    const QString parentDir = slash <= 0 ? QStringLiteral("/") : target.left(slash);
    const QString baseName = target.mid(slash + 1);
    if (baseName.isEmpty() || baseName == QStringLiteral(".") || baseName == QStringLiteral("..")) {
        result.status = SaveStatus::IoError;
        result.error = QStringLiteral("Invalid target path: %1").arg(requested);
        return result;
    }
    const QByteArray encodedName = QFile::encodeName(baseName);

    if (!expected.exists) {
        if (!VaultUtils::ensureDirectoryNoFollow(parentDir, &vaultError)) {
            result.status = SaveStatus::IoError;
            result.error = vaultError;
            return result;
        }
    }
    int parentErr = 0;
    FdGuard parentFd(VaultUtils::openDirectoryFd(parentDir, &vaultError, &parentErr));
    if (parentFd.fd < 0) {
        if (expected.exists && (parentErr == ENOENT || parentErr == ENOTDIR)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was deleted outside Mnemora.");
        } else {
            result.status = SaveStatus::IoError;
            result.error = vaultError;
        }
        return result;
    }

    struct stat existingStat{};
    bool targetExists = ::fstatat(parentFd.fd, encodedName.constData(), &existingStat,
                                  AT_SYMLINK_NOFOLLOW) == 0;
    if (targetExists && S_ISLNK(existingStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = QStringLiteral("Refusing to write through a symlink: %1")
                           .arg(target);
        return result;
    }
    if (targetExists && !S_ISREG(existingStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = QStringLiteral("Target is not a regular file: %1").arg(target);
        return result;
    }

    if (expected.exists) {
        if (!targetExists) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was deleted outside Mnemora.");
            return result;
        }
        FdGuard readFd(::openat(parentFd.fd, encodedName.constData(),
                                O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
        if (readFd.fd < 0) {
            if (errno == ENOENT || errno == ELOOP || errno == ENOTDIR) {
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was deleted outside Mnemora.");
            } else {
                result.status = SaveStatus::IoError;
                result.error = errnoString();
            }
            return result;
        }
        struct stat readStat{};
        if (::fstat(readFd.fd, &readStat) != 0 || !S_ISREG(readStat.st_mode)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was replaced outside Mnemora.");
            return result;
        }
        QByteArray currentBytes;
        QString readError;
        if (!readAllFd(readFd.fd, MaxFileBytes, &currentBytes, &readError)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (sha256(currentBytes) != expected.sha256) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (expected.device != 0 || expected.inode != 0) {
            if (static_cast<quint64>(readStat.st_dev) != expected.device
                || static_cast<quint64>(readStat.st_ino) != expected.inode) {
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was replaced outside Mnemora.");
                return result;
            }
        }
        existingStat = readStat;
    } else if (targetExists && !options.forceOverwrite) {
        result.status = SaveStatus::Conflict;
        result.error = QStringLiteral("A file appeared at the target path.");
        return result;
    }

    bool needsInPlace = false;
    if (targetExists) {
        const bool hardlinks = existingStat.st_nlink > 1;
        const bool otherOwner = existingStat.st_uid != ::geteuid();
        const bool otherGroup = existingStat.st_gid != ::getegid();
        const bool specialBits = (existingStat.st_mode & (S_ISUID | S_ISGID | S_ISVTX)) != 0;
        bool xattrs = false;
        FdGuard attrFd(::openat(parentFd.fd, encodedName.constData(),
                                O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
        if (attrFd.fd >= 0) {
            struct stat attrStat{};
            if (::fstat(attrFd.fd, &attrStat) == 0 && S_ISREG(attrStat.st_mode)
                && attrStat.st_dev == existingStat.st_dev
                && attrStat.st_ino == existingStat.st_ino) {
                xattrs = fdHasXattrs(attrFd.fd);
            }
        }
        needsInPlace = hardlinks || otherOwner || otherGroup || specialBits || xattrs;
    }

    if (needsInPlace && !options.allowInPlace) {
        result.status = SaveStatus::NeedsInPlace;
        result.error = QStringLiteral("Atomic replace would lose file metadata; in-place write needs confirmation.");
        return result;
    }

    QString writeError;
    if (needsInPlace) {
        FdGuard fd(::openat(parentFd.fd, encodedName.constData(),
                            O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
        if (fd.fd < 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        struct stat fdStat{};
        if (::fstat(fd.fd, &fdStat) != 0 || !S_ISREG(fdStat.st_mode)) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        if (expected.exists
            && (static_cast<quint64>(fdStat.st_dev) != expected.device
                || static_cast<quint64>(fdStat.st_ino) != expected.inode)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was replaced outside Mnemora.");
            return result;
        }
        QByteArray currentBytes;
        QString readError;
        if (!readAllFd(fd.fd, MaxFileBytes, &currentBytes, &readError)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (expected.exists && sha256(currentBytes) != expected.sha256) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (::lseek(fd.fd, 0, SEEK_SET) < 0 || ::ftruncate(fd.fd, 0) != 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        if (!writeAll(fd.fd, bytes) || !fsyncFd(fd.fd)) {
            const int savedErr = errno;
            ::ftruncate(fd.fd, 0);
            ::lseek(fd.fd, 0, SEEK_SET);
            writeAll(fd.fd, currentBytes);
            fsyncFd(fd.fd);
            result.status = SaveStatus::IoError;
            result.error = errnoString(savedErr);
            return result;
        }
    } else {
        mode_t mode = 0;
        if (targetExists) {
            mode = existingStat.st_mode & 07777;
        } else {
            const mode_t mask = ::umask(0);
            ::umask(mask);
            mode = static_cast<mode_t>(0666 & ~mask);
        }

        QByteArray tempName;
        FdGuard tempFd;
        for (int attempt = 0; attempt < 32; ++attempt) {
            tempName = safeTempName();
            tempFd.fd = ::openat(parentFd.fd, tempName.constData(),
                                 O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (tempFd.fd >= 0)
                break;
            if (errno != EEXIST) {
                result.status = SaveStatus::IoError;
                result.error = errnoString();
                return result;
            }
        }
        if (tempFd.fd < 0) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Cannot create temporary file.");
            return result;
        }
        auto cleanupTemp = [&] { ::unlinkat(parentFd.fd, tempName.constData(), 0); };
        if (::fchmod(tempFd.fd, mode) != 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            cleanupTemp();
            return result;
        }
        if (!writeAll(tempFd.fd, bytes) || !fsyncFd(tempFd.fd)) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            cleanupTemp();
            return result;
        }
        if (::close(tempFd.fd) != 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            tempFd.fd = -1;
            cleanupTemp();
            return result;
        }
        tempFd.fd = -1;

        if (expected.exists && !options.forceOverwrite) {
            FdGuard verifyFd(::openat(parentFd.fd, encodedName.constData(),
                                      O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
            if (verifyFd.fd < 0) {
                cleanupTemp();
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was deleted outside Mnemora.");
                return result;
            }
            struct stat verifyStat{};
            if (::fstat(verifyFd.fd, &verifyStat) != 0 || !S_ISREG(verifyStat.st_mode)) {
                cleanupTemp();
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was replaced outside Mnemora.");
                return result;
            }
            QByteArray currentBytes;
            QString readError;
            if (!readAllFd(verifyFd.fd, MaxFileBytes, &currentBytes, &readError)
                || sha256(currentBytes) != expected.sha256) {
                cleanupTemp();
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File changed outside Mnemora.");
                return result;
            }
            if (static_cast<quint64>(verifyStat.st_dev) != expected.device
                || static_cast<quint64>(verifyStat.st_ino) != expected.inode) {
                cleanupTemp();
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was replaced outside Mnemora.");
                return result;
            }
        }
        if (!expected.exists && !options.forceOverwrite) {
            struct stat appeared{};
            if (::fstatat(parentFd.fd, encodedName.constData(), &appeared,
                          AT_SYMLINK_NOFOLLOW) == 0) {
                cleanupTemp();
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("A file appeared at the target path.");
                return result;
            }
        }

        int renameResult = -1;
        if (!expected.exists && !options.forceOverwrite) {
            renameResult = static_cast<int>(::syscall(SYS_renameat2, parentFd.fd,
                                                      tempName.constData(), parentFd.fd,
                                                      encodedName.constData(),
                                                      RENAME_NOREPLACE));
        } else {
            renameResult = ::renameat(parentFd.fd, tempName.constData(), parentFd.fd,
                                      encodedName.constData());
        }
        if (renameResult != 0) {
            const int renameErr = errno;
            cleanupTemp();
            if ((renameErr == EEXIST || renameErr == EACCES) && !expected.exists) {
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("A file appeared at the target path.");
            } else {
                result.status = SaveStatus::IoError;
                result.error = errnoString(renameErr);
            }
            return result;
        }
        fsyncFd(parentFd.fd);
    }

    struct stat newStat{};
    if (::fstatat(parentFd.fd, encodedName.constData(), &newStat, AT_SYMLINK_NOFOLLOW) != 0
        || !S_ISREG(newStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = errnoString();
        return result;
    }
    result.status = SaveStatus::Ok;
    result.identity = identityFromStat(requested, target, newStat, bytes, rootCanonical);
    return result;
}

} // namespace

QByteArray sha256(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

ReadResult readFile(const QString &path, qint64 maxBytes, const QString &vaultRoot)
{
    ReadResult result;
    const QFileInfo info(path);
    result.identity.requestedPath = info.absoluteFilePath();

    if (!vaultRoot.isEmpty()) {
        QString rootError;
        const QString rootCanonical = VaultUtils::canonicalRootPath(vaultRoot, &rootError);
        if (rootCanonical.isEmpty()) {
            result.status = ReadStatus::IoError;
            result.error = rootError.isEmpty() ? QStringLiteral("Vault root is not a directory.")
                                               : rootError;
            return result;
        }
        const QString requested = cleanAbsolute(path);
        if (!VaultUtils::pathInside(requested, rootCanonical)) {
            result.status = ReadStatus::IoError;
            result.error = QStringLiteral("Path is outside the vault root.");
            return result;
        }
        const QString rel = requested == rootCanonical
                                ? QString()
                                : requested.mid(rootCanonical.size() + 1);
        QByteArray bytes;
        struct stat st{};
        QString vaultError;
        const VaultUtils::RootReadStatus status = VaultUtils::readFileInsideRoot(
            rootCanonical, rel, maxBytes, &bytes, &st, &vaultError);
        if (status == VaultUtils::RootReadStatus::NotFound) {
            result.status = ReadStatus::NotFound;
            result.error = QStringLiteral("File not found: %1").arg(path);
            return result;
        }
        if (status != VaultUtils::RootReadStatus::Ok) {
            result.status = ReadStatus::IoError;
            result.error = vaultError;
            return result;
        }
        result.status = ReadStatus::Ok;
        result.bytes = bytes;
        result.identity = identityFromStat(requested, requested, st, bytes, rootCanonical);
        return result;
    }

    QString openPath = path;
    const QByteArray encoded = QFile::encodeName(openPath);
    const int fd = ::open(encoded.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENOENT) {
            result.status = ReadStatus::NotFound;
            result.error = QStringLiteral("File not found: %1").arg(path);
        } else {
            result.status = ReadStatus::IoError;
            result.error = errnoString();
        }
        return result;
    }

    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        result.status = ReadStatus::IoError;
        result.error = errnoString();
        ::close(fd);
        return result;
    }
    if (S_ISDIR(st.st_mode)) {
        result.status = ReadStatus::IoError;
        result.error = QStringLiteral("Path is a directory: %1").arg(path);
        ::close(fd);
        return result;
    }
    if (!S_ISREG(st.st_mode)) {
        result.status = ReadStatus::IoError;
        result.error = QStringLiteral("Path is not a regular file: %1").arg(path);
        ::close(fd);
        return result;
    }
    if (maxBytes > 0 && st.st_size > maxBytes) {
        result.status = ReadStatus::IoError;
        result.error = QStringLiteral("File is too large: %1").arg(path);
        ::close(fd);
        return result;
    }

    QByteArray bytes;
    bytes.reserve(static_cast<qsizetype>(qMin<qint64>(st.st_size,
                                                      maxBytes > 0 ? maxBytes : st.st_size)));
    char buffer[64 * 1024];
    bool ok = true;
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR)
                continue;
            result.status = ReadStatus::IoError;
            result.error = errnoString();
            ok = false;
            break;
        }
        if (count == 0)
            break;
        if (maxBytes > 0 && bytes.size() + count > maxBytes) {
            result.status = ReadStatus::IoError;
            result.error = QStringLiteral("File is too large: %1").arg(path);
            ok = false;
            break;
        }
        bytes.append(buffer, static_cast<qsizetype>(count));
    }
    ::close(fd);
    if (!ok)
        return result;

    QString resolved = QFileInfo(openPath).canonicalFilePath();
    if (resolved.isEmpty())
        resolved = QFileInfo(openPath).absoluteFilePath();

    result.status = ReadStatus::Ok;
    result.bytes = bytes;
    result.identity = identityFromStat(result.identity.requestedPath, resolved, st, bytes);
    return result;
}

ExternalState checkExternal(const FileIdentity &snapshot)
{
    if (!snapshot.vaultRoot.isEmpty()) {
        const QString rootCanonical = VaultUtils::canonicalRootPath(snapshot.vaultRoot);
        if (rootCanonical.isEmpty())
            return ExternalState::Deleted;
        const QString requested = cleanAbsolute(snapshot.requestedPath);
        if (!VaultUtils::pathInside(requested, rootCanonical))
            return ExternalState::Deleted;
        const QString rel = requested == rootCanonical
                                ? QString()
                                : requested.mid(rootCanonical.size() + 1);
        QByteArray bytes;
        QString error;
        const VaultUtils::RootReadStatus status = VaultUtils::readFileInsideRoot(
            rootCanonical, rel, MaxFileBytes, &bytes, nullptr, &error);
        if (status != VaultUtils::RootReadStatus::Ok)
            return ExternalState::Deleted;
        if (!snapshot.resolvedPath.isEmpty() && snapshot.resolvedPath != requested)
            return ExternalState::Deleted;
        return sha256(bytes) == snapshot.sha256 ? ExternalState::Unchanged
                                                : ExternalState::Changed;
    }

    struct stat requestedStat{};
    const bool requestedExists = VaultUtils::lstatPath(snapshot.requestedPath, &requestedStat);
    if (!snapshot.exists) {
        if (requestedExists)
            return ExternalState::Changed;
        return ExternalState::Unchanged;
    }

    const QFileInfo requested(snapshot.requestedPath);
    const QString canonical = requested.canonicalFilePath();
    if (!requested.exists() || canonical.isEmpty() || canonical != snapshot.resolvedPath)
        return ExternalState::Deleted;

    QByteArray bytes;
    QString error;
    if (!readRegularBytes(snapshot.resolvedPath, MaxFileBytes, &bytes, &error))
        return ExternalState::Deleted;
    return sha256(bytes) == snapshot.sha256 ? ExternalState::Unchanged : ExternalState::Changed;
}

SaveResult saveFile(const QString &path, const FileIdentity &expected,
                    const QByteArray &bytes, const SaveOptions &options)
{
    const QString requested = QFileInfo(path).absoluteFilePath();
    if (!options.vaultRoot.isEmpty())
        return saveFileInVault(requested, expected, bytes, options);

    SaveResult result;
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
        if (VaultUtils::entryExists(requested) && !options.forceOverwrite) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("A file appeared at the target path.");
            return result;
        }
    }

    QFileInfo requestedInfo(requested);
    QString targetPath;
    struct stat requestedLstat{};
    const bool requestedIsLink = VaultUtils::lstatPath(requested, &requestedLstat)
                                 && S_ISLNK(requestedLstat.st_mode);
    if (requestedIsLink && !expected.exists) {
        result.status = SaveStatus::Conflict;
        result.error = QStringLiteral("A symlink appeared at the target path.");
        return result;
    }
    if (!expected.exists) {
        targetPath = requested;
    } else if (requestedInfo.exists()) {
        targetPath = requestedInfo.canonicalFilePath();
        if (targetPath.isEmpty()) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Cannot resolve symlink target for: %1").arg(requested);
            return result;
        }
        if (requestedIsLink
            && QDir::cleanPath(targetPath) != QDir::cleanPath(expected.resolvedPath)) {
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was replaced outside Mnemora.");
            return result;
        }
    } else {
        if (requestedIsLink) {
            result.status = SaveStatus::IoError;
            result.error = QStringLiteral("Target symlink is broken: %1").arg(requested);
            return result;
        }
        targetPath = requested;
    }

    struct stat existingStat{};
    bool targetExists = VaultUtils::lstatPath(targetPath, &existingStat);
    if (targetExists && S_ISLNK(existingStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = QStringLiteral("Refusing to write through a symlink: %1").arg(targetPath);
        return result;
    }
    if (targetExists && !S_ISREG(existingStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = QStringLiteral("Target is not a regular file: %1").arg(targetPath);
        return result;
    }

    if (expected.exists && targetExists
        && (static_cast<quint64>(existingStat.st_dev) != expected.device
            || static_cast<quint64>(existingStat.st_ino) != expected.inode)) {
        result.status = SaveStatus::Conflict;
        result.error = QStringLiteral("File was replaced outside Mnemora.");
        return result;
    }

    bool needsInPlace = false;
    if (targetExists) {
        const bool hardlinks = existingStat.st_nlink > 1;
        const bool otherOwner = existingStat.st_uid != ::geteuid();
        const bool otherGroup = existingStat.st_gid != ::getegid();
        const bool specialBits = (existingStat.st_mode & (S_ISUID | S_ISGID | S_ISVTX)) != 0;
        bool xattrs = false;
        const QByteArray attrEncoded = QFile::encodeName(targetPath);
        FdGuard attrFd(::open(attrEncoded.constData(),
                               O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
        if (attrFd.fd >= 0) {
            struct stat attrStat{};
            if (::fstat(attrFd.fd, &attrStat) == 0 && S_ISREG(attrStat.st_mode)
                && attrStat.st_dev == existingStat.st_dev
                && attrStat.st_ino == existingStat.st_ino) {
                xattrs = fdHasXattrs(attrFd.fd);
            }
        }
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
        const int fd = ::open(encoded.constData(),
                              O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (fd < 0) {
            result.status = SaveStatus::IoError;
            result.error = errnoString();
            return result;
        }
        struct stat fdStat{};
        if (::fstat(fd, &fdStat) != 0 || !S_ISREG(fdStat.st_mode)) {
            writeError = errnoString();
            ::close(fd);
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }
        if (expected.exists
            && (static_cast<quint64>(fdStat.st_dev) != expected.device
                || static_cast<quint64>(fdStat.st_ino) != expected.inode)) {
            ::close(fd);
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File was replaced outside Mnemora.");
            return result;
        }
        QByteArray currentBytes;
        QString readError;
        if (!readAllFd(fd, MaxFileBytes, &currentBytes, &readError)) {
            ::close(fd);
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (expected.exists && sha256(currentBytes) != expected.sha256) {
            ::close(fd);
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("File changed outside Mnemora.");
            return result;
        }
        if (::lseek(fd, 0, SEEK_SET) < 0 || ::ftruncate(fd, 0) != 0) {
            writeError = errnoString();
            ::close(fd);
            result.status = SaveStatus::IoError;
            result.error = writeError;
            return result;
        }
        if (!writeAll(fd, bytes) || ::fsync(fd) != 0) {
            writeError = errnoString();
            ::ftruncate(fd, 0);
            ::lseek(fd, 0, SEEK_SET);
            writeAll(fd, currentBytes);
            ::fsync(fd);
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

        if (expected.exists && !options.forceOverwrite) {
            const ExternalState external = checkExternal(expected);
            if (external != ExternalState::Unchanged) {
                ::unlink(tempTemplate.constData());
                result.status = SaveStatus::Conflict;
                result.error = external == ExternalState::Deleted
                                   ? QStringLiteral("File was deleted outside Mnemora.")
                                   : QStringLiteral("File changed outside Mnemora.");
                return result;
            }
        }
        if (!expected.exists && !options.forceOverwrite
            && VaultUtils::entryExists(targetPath)) {
            ::unlink(tempTemplate.constData());
            result.status = SaveStatus::Conflict;
            result.error = QStringLiteral("A file appeared at the target path.");
            return result;
        }
        if (expected.exists && !options.forceOverwrite) {
            struct stat finalStat{};
            if (!VaultUtils::lstatPath(targetPath, &finalStat)
                || S_ISLNK(finalStat.st_mode) || !S_ISREG(finalStat.st_mode)
                || static_cast<quint64>(finalStat.st_dev) != expected.device
                || static_cast<quint64>(finalStat.st_ino) != expected.inode) {
                ::unlink(tempTemplate.constData());
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("File was replaced outside Mnemora.");
                return result;
            }
        }

        const QByteArray encodedTarget = QFile::encodeName(targetPath);
        int renameResult = -1;
        if (!expected.exists && !options.forceOverwrite) {
            renameResult = static_cast<int>(::syscall(SYS_renameat2, AT_FDCWD,
                                                      tempTemplate.constData(), AT_FDCWD,
                                                      encodedTarget.constData(),
                                                      RENAME_NOREPLACE));
        } else {
            renameResult = ::rename(tempTemplate.constData(), encodedTarget.constData());
        }
        if (renameResult != 0) {
            writeError = errnoString();
            ::unlink(tempTemplate.constData());
            if ((errno == EEXIST || errno == EACCES) && !expected.exists) {
                result.status = SaveStatus::Conflict;
                result.error = QStringLiteral("A file appeared at the target path.");
            } else {
                result.status = SaveStatus::IoError;
                result.error = writeError;
            }
            return result;
        }
        fsyncDirectory(dir);
    }

    struct stat newStat{};
    if (!statPath(targetPath, &newStat) || !S_ISREG(newStat.st_mode)) {
        result.status = SaveStatus::IoError;
        result.error = errnoString();
        return result;
    }

    QString resolved = targetPath;
    const QString canonical = QFileInfo(targetPath).canonicalFilePath();
    if (!canonical.isEmpty())
        resolved = canonical;
    result.status = SaveStatus::Ok;
    result.identity = identityFromStat(requested, resolved, newStat, bytes);
    return result;
}

} // namespace FileIO
