#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace FileIO {

struct FileIdentity {
    bool exists = false;
    QString requestedPath;
    QString resolvedPath;
    QString vaultRoot;
    qint64 size = 0;
    qint64 mtimeNs = 0;
    quint64 device = 0;
    quint64 inode = 0;
    QByteArray sha256;
};

enum class ReadStatus { Ok, NotFound, IoError };

struct ReadResult {
    ReadStatus status = ReadStatus::IoError;
    QByteArray bytes;
    FileIdentity identity;
    QString error;
};

enum class ExternalState { Unchanged, Changed, Deleted };

enum class SaveStatus { Ok, Conflict, NeedsInPlace, IoError };

struct SaveOptions {
    bool allowInPlace = false;
    bool forceOverwrite = false;
    QString vaultRoot;
};

struct SaveResult {
    SaveStatus status = SaveStatus::IoError;
    FileIdentity identity;
    QString error;
};

constexpr qint64 MaxFileBytes = 64LL * 1024 * 1024;

QByteArray sha256(const QByteArray &bytes);

ReadResult readFile(const QString &path, qint64 maxBytes = MaxFileBytes,
                    const QString &vaultRoot = QString());

// Checks whether the file is still the version described by snapshot. A
// symlink retarget, deletion, or different content counts as an external
// change; equal content is unchanged.
ExternalState checkExternal(const FileIdentity &snapshot);

// Atomic write through a temporary file in the target directory. Falls back
// to an in-place write only when metadata would be lost and allowInPlace is
// set. A changed or deleted file is never overwritten unless forceOverwrite
// is set.
SaveResult saveFile(const QString &path, const FileIdentity &expected,
                    const QByteArray &bytes, const SaveOptions &options = {});

} // namespace FileIO
