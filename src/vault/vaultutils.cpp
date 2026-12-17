#include "vaultutils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

namespace VaultUtils {
namespace {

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

bool copyRecursive(const QString &src, const QString &dst, QString *error)
{
    const QFileInfo info(src);
    if (info.isSymLink()) {
        const QString target = QFile::symLinkTarget(src);
        if (target.isEmpty()) {
            if (error)
                *error = QStringLiteral("Cannot read symlink target: %1").arg(src);
            return false;
        }
        if (!QFile::link(target, dst)) {
            if (error)
                *error = QStringLiteral("Cannot create symlink: %1").arg(dst);
            return false;
        }
        return true;
    }

    if (info.isDir()) {
        if (!QDir().mkpath(dst)) {
            if (error)
                *error = QStringLiteral("Cannot create directory: %1").arg(dst);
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

    if (!QFile::copy(src, dst)) {
        if (error)
            *error = QStringLiteral("Cannot copy file: %1").arg(src);
        return false;
    }
    return true;
}

bool removeRecursive(const QString &path, QString *error)
{
    const QFileInfo info(path);
    if (info.isSymLink()) {
        if (!QFile::remove(path)) {
            if (error)
                *error = QStringLiteral("Cannot remove symlink: %1").arg(path);
            return false;
        }
        return true;
    }

    if (info.isDir()) {
        const QFileInfoList children = QDir(path).entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
            QDir::Name);
        for (const QFileInfo &child : children) {
            if (!removeRecursive(child.absoluteFilePath(), error))
                return false;
        }
        if (!QDir().rmdir(path)) {
            if (error)
                *error = QStringLiteral("Cannot remove directory: %1").arg(path);
            return false;
        }
        return true;
    }

    if (info.exists() || info.isSymLink()) {
        if (!QFile::remove(path)) {
            if (error)
                *error = QStringLiteral("Cannot remove file: %1").arg(path);
            return false;
        }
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

bool entryExists(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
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
        if (error)
            *error = QStringLiteral("Destination already exists: %1").arg(dst);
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
        if (error)
            *error = QStringLiteral("Destination already exists: %1").arg(dst);
        return false;
    }
    if (QFile::rename(src, dst))
        return true;

    QString copyError;
    if (!copyRecursive(src, dst, &copyError)) {
        QString ignored;
        removeRecursive(dst, &ignored);
        if (error)
            *error = copyError;
        return false;
    }
    QString removeError;
    if (!removeRecursive(src, &removeError)) {
        if (error)
            *error = removeError;
        return false;
    }
    return true;
}

bool trashEntry(const QString &path, QString *error)
{
    if (qEnvironmentVariableIsSet("MNEMORA_TRASH_DISABLED")) {
        if (error)
            *error = QStringLiteral("Trash is disabled.");
        return false;
    }

    const QString gio = QStandardPaths::findExecutable(QStringLiteral("gio"));
    if (gio.isEmpty()) {
        if (error)
            *error = QStringLiteral("gio is not installed.");
        return false;
    }

    QProcess process;
    process.start(gio, {QStringLiteral("trash"), path});
    if (!process.waitForStarted(3000)) {
        if (error)
            *error = process.errorString();
        return false;
    }
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(1000);
        if (error)
            *error = QStringLiteral("Trash operation timed out.");
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error)
            *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        return false;
    }
    if (entryExists(path)) {
        if (error)
            *error = QStringLiteral("File still exists after moving to trash.");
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

} // namespace VaultUtils
