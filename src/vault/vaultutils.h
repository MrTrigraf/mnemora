#pragma once

#include <QByteArray>
#include <QString>
#include <sys/stat.h>

namespace VaultUtils {

constexpr qint64 MaxControlFileBytes = 1024 * 1024;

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

QString resolveInsideRoot(const QString &root, const QString &rel, bool allowMissing,
                          QString *error = nullptr);
QString resolveAbsoluteInsideRoot(const QString &root, const QString &absPath, bool allowMissing,
                                  QString *error = nullptr);
bool writeNewFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                          QString *error = nullptr);
bool replaceFileNoFollow(const QString &dirAbs, const QString &name, const QByteArray &bytes,
                         QString *error = nullptr);
bool mkdirNoFollow(const QString &dirAbs, const QString &name, QString *error = nullptr);
bool readFileNoFollow(const QString &dirAbs, const QString &name, qint64 maxBytes,
                      QByteArray *out, QString *error = nullptr);
bool lstatPath(const QString &path, struct stat *out);

} // namespace VaultUtils
