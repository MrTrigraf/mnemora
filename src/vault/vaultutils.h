#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <sys/stat.h>

namespace VaultUtils {

constexpr qint64 MaxControlFileBytes = 1024 * 1024;

struct DirEntry {
    QString name;
    bool isDir = false;
    bool isRegular = false;
    bool isSymlink = false;
};

enum class RootReadStatus { Ok, NotFound, Error };

bool isBinaryName(const QString &name);
bool isAlwaysHiddenName(const QString &name);
bool isValidName(const QString &name);
bool entryExists(const QString &path);
QString suggestFreeName(const QString &dirPath, const QString &name);
QString duplicateName(const QString &dirPath, const QString &name, bool isDir);
bool copyEntry(const QString &src, const QString &dst, QString *error = nullptr);
bool removeEntry(const QString &path, QString *error = nullptr);
bool moveEntry(const QString &src, const QString &dst, QString *error = nullptr);
bool trashEntry(const QString &path, QString *error = nullptr);
QString cleanRelPath(const QString &rel, bool *ok = nullptr);
bool pathInside(const QString &path, const QString &root);

QString canonicalRootPath(const QString &root, QString *error = nullptr);
bool rememberRootIdentity(const QString &root, QString *error = nullptr);
QString resolveInsideRoot(const QString &root, const QString &rel, bool allowMissing,
                          QString *error = nullptr);
QString resolveAbsoluteInsideRoot(const QString &root, const QString &absPath, bool allowMissing,
                                  QString *error = nullptr);
int openDirectoryFd(const QString &dirAbs, QString *error = nullptr, int *errnoOut = nullptr);
bool ensureDirectoryNoFollow(const QString &dirAbs, QString *error = nullptr);
RootReadStatus readFileInsideRoot(const QString &root, const QString &rel, qint64 maxBytes,
                                  QByteArray *out, struct stat *statOut = nullptr,
                                  QString *error = nullptr);
bool lstatInsideRoot(const QString &root, const QString &rel, struct stat *out,
                     bool *exists = nullptr, QString *error = nullptr);
bool listDirectoryInsideRoot(const QString &root, const QString &relDir,
                             QVector<DirEntry> *entries, QString *error = nullptr);
bool writeNewFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                          QString *error = nullptr);
bool writeNewFileAtomicNoFollow(const QString &dirAbs, const QString &name,
                                const QByteArray &bytes, QString *error = nullptr);
bool readAbsoluteNoFollow(const QString &path, qint64 maxBytes, QByteArray *out,
                          QString *error = nullptr);
bool lstatAbsoluteNoFollow(const QString &path, struct stat *out, bool *exists = nullptr,
                           QString *error = nullptr);
bool replaceFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                         QString *error = nullptr);
bool mkdirNoFollow(const QString &dirAbs, const QString &name, QString *error = nullptr);
bool readFileNoFollow(const QString &dirAbs, const QString &name, qint64 maxBytes,
                      QByteArray *out, QString *error = nullptr);
bool lstatPath(const QString &path, struct stat *out);

} // namespace VaultUtils
