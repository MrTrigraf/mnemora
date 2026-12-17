#pragma once

#include <QString>

namespace VaultUtils {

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

} // namespace VaultUtils
