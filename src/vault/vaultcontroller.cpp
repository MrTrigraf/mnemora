#include "vaultcontroller.h"
#include "vaultutils.h"
#include "../images/imageutils.h"

#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QUrl>
#include <QVariantMap>
#include <algorithm>
#include <cerrno>
#include <functional>

VaultController::VaultController(QObject *parent)
    : QObject(parent), m_tree(new VaultTreeModel(this))
{
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    m_collator.setNumericMode(true);

    m_watchDebounce.setSingleShot(true);
    m_watchDebounce.setInterval(200);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        m_watchDebounce.start();
    });
    connect(&m_watchDebounce, &QTimer::timeout, this, &VaultController::refreshFromWatchers);
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        connect(clipboard, &QClipboard::dataChanged, this, [this] {
            emit clipboardChanged();
        });
    }
}

QString VaultController::rootName() const
{
    if (m_rootPath.isEmpty())
        return {};
    const QString name = QFileInfo(m_rootPath).fileName();
    return name.isEmpty() ? m_rootPath : name;
}

QString VaultController::selectedName() const
{
    const auto it = m_nodes.constFind(m_selectedRelPath);
    if (it == m_nodes.constEnd())
        return {};
    return it->name;
}

bool VaultController::selectedIsDir() const
{
    const auto it = m_nodes.constFind(m_selectedRelPath);
    return it != m_nodes.constEnd() && it->isDir;
}

QString VaultController::pendingDeleteName() const
{
    if (m_pendingDeleteRel.isEmpty())
        return {};
    return QFileInfo(m_pendingDeleteRel).fileName();
}

QString VaultController::absForRel(const QString &relPath) const
{
    if (relPath.isEmpty())
        return m_rootPath;
    return m_rootPath + QLatin1Char('/') + relPath;
}

QString VaultController::absolutePath(const QString &relPath) const
{
    if (!isOpen())
        return {};
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok)
        return {};
    return VaultUtils::resolveInsideRoot(m_rootPath, clean, true);
}

bool VaultController::resolveNoSymlink(const QString &relPath, bool allowMissing,
                                       QString *cleanOut, QString *absOut) const
{
    if (!isOpen())
        return false;
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok)
        return false;
    const QString resolved = VaultUtils::resolveInsideRoot(m_rootPath, clean, allowMissing);
    if (resolved.isEmpty())
        return false;
    const QString expected = clean.isEmpty() ? m_rootPath
                                             : m_rootPath + QLatin1Char('/') + clean;
    if (QDir::cleanPath(expected) != resolved)
        return false;
    if (cleanOut)
        *cleanOut = clean;
    if (absOut)
        *absOut = resolved;
    return true;
}

QString VaultController::relativePath(const QString &absPath) const
{
    if (!isOpen() || absPath.isEmpty())
        return {};
    const QString absolute = QDir::cleanPath(QFileInfo(absPath).absoluteFilePath());
    if (!VaultUtils::pathInside(absolute, m_rootPath))
        return {};
    const QString rel = absolute == m_rootPath ? QString()
                                               : absolute.mid(m_rootPath.size() + 1);
    QString error;
    if (VaultUtils::resolveInsideRoot(m_rootPath, rel, true, &error).isEmpty())
        return {};
    return rel;
}

QString VaultController::parentRel(const QString &relPath) const
{
    const int slash = relPath.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : relPath.left(slash);
}

QString VaultController::targetDir() const
{
    if (m_selectedRelPath.isEmpty())
        return {};
    const auto it = m_nodes.constFind(m_selectedRelPath);
    if (it == m_nodes.constEnd())
        return {};
    if (it->isDir)
        return m_selectedRelPath;
    return parentRel(m_selectedRelPath);
}

bool VaultController::insideRoot(const QString &canonicalPath) const
{
    return VaultUtils::pathInside(canonicalPath, m_rootPath);
}

bool VaultController::relItemExists(const QString &relPath) const
{
    if (!isOpen() || relPath.isEmpty())
        return false;
    const QString resolved = VaultUtils::resolveInsideRoot(m_rootPath, relPath, false);
    return !resolved.isEmpty() && VaultUtils::entryExists(resolved);
}

QString VaultController::destDirAbs(const QString &destDirRel, bool *ok) const
{
    if (ok)
        *ok = false;
    if (!isOpen())
        return {};
    bool valid = false;
    const QString clean = VaultUtils::cleanRelPath(destDirRel, &valid);
    if (!valid)
        return {};
    const QString canonical = VaultUtils::resolveInsideRoot(m_rootPath, clean, false);
    if (canonical.isEmpty())
        return {};
    const QFileInfo info(canonical);
    if (!info.exists() || !info.isDir())
        return {};
    if (ok)
        *ok = true;
    return canonical;
}

QString VaultController::dirAbsForNewChild(const QString &parentRelPath, bool *ok) const
{
    bool dirOk = false;
    const QString dir = destDirAbs(parentRelPath, &dirOk);
    if (ok)
        *ok = dirOk;
    return dir;
}

bool VaultController::readChildren(const QString &relPath,
                                   QVector<VaultUtils::DirEntry> *entries) const
{
    if (!entries)
        return false;
    entries->clear();
    QVector<VaultUtils::DirEntry> raw;
    if (!VaultUtils::listDirectoryInsideRoot(m_rootPath, relPath, &raw))
        return false;

    QVector<VaultUtils::DirEntry> filtered;
    for (VaultUtils::DirEntry entry : raw) {
        if (VaultUtils::isAlwaysHiddenName(entry.name))
            continue;
        if (entry.name.startsWith(QLatin1Char('.')) && !m_showHidden)
            continue;

        if (entry.isSymlink) {
            const QString childRel = relPath.isEmpty()
                                         ? entry.name
                                         : relPath + QLatin1Char('/') + entry.name;
            const QString target = QFileInfo(absForRel(childRel)).canonicalFilePath();
            if (target.isEmpty() || !insideRoot(target))
                continue;
            struct stat targetStat{};
            if (::stat(QFile::encodeName(target).constData(), &targetStat) != 0
                || !S_ISREG(targetStat.st_mode)) {
                continue;
            }
            entry.isDir = false;
            entry.isRegular = true;
        }
        if (!entry.isDir && !entry.isRegular)
            continue;
        if (!entry.isDir && VaultUtils::isBinaryName(entry.name)
            && !ImageUtils::isImageName(entry.name))
            continue;
        if (entry.isSymlink && !entry.isDir && ImageUtils::isImageName(entry.name))
            continue;
        filtered.append(entry);
    }

    std::sort(filtered.begin(), filtered.end(),
              [this](const VaultUtils::DirEntry &a, const VaultUtils::DirEntry &b) {
                  if (a.isDir != b.isDir)
                      return a.isDir;
                  const int compared = m_collator.compare(a.name, b.name);
                  if (compared != 0)
                      return compared < 0;
                  return a.name < b.name;
              });
    *entries = filtered;
    return true;
}

VaultController::Node *VaultController::findNode(const QString &relPath)
{
    const auto it = m_nodes.find(relPath);
    return it == m_nodes.end() ? nullptr : &it.value();
}

const VaultController::Node *VaultController::findNode(const QString &relPath) const
{
    const auto it = m_nodes.constFind(relPath);
    return it == m_nodes.constEnd() ? nullptr : &it.value();
}

void VaultController::eraseSubtree(const QString &relPath)
{
    if (relPath.isEmpty())
        return;
    const QString prefix = relPath + QLatin1Char('/');
    const QStringList keys = m_nodes.keys();
    for (const QString &key : keys) {
        if (key == relPath || key.startsWith(prefix))
            m_nodes.remove(key);
    }
}

bool VaultController::reloadDirectory(const QString &relPath)
{
    const auto nodeIt = m_nodes.constFind(relPath);
    if (nodeIt == m_nodes.constEnd() || !nodeIt->isDir)
        return false;

    QVector<VaultUtils::DirEntry> entries;
    if (!readChildren(relPath, &entries))
        return false;

    QStringList newChildren;
    newChildren.reserve(entries.size());
    for (const VaultUtils::DirEntry &entry : entries) {
        newChildren.append(relPath.isEmpty() ? entry.name
                                             : relPath + QLatin1Char('/') + entry.name);
    }

    const QStringList oldChildren = nodeIt->children;

    for (const VaultUtils::DirEntry &entry : entries) {
        const QString childRel = relPath.isEmpty() ? entry.name
                                                   : relPath + QLatin1Char('/') + entry.name;
        const bool isDir = entry.isDir;
        const bool symLink = entry.isSymlink;
        const auto existing = m_nodes.constFind(childRel);
        if (existing != m_nodes.constEnd() && existing->isDir == isDir) {
            Node updated = existing.value();
            updated.name = entry.name;
            updated.symLink = symLink;
            m_nodes.insert(childRel, updated);
        } else {
            if (existing != m_nodes.constEnd())
                eraseSubtree(childRel);
            Node node;
            node.relPath = childRel;
            node.name = entry.name;
            node.isDir = isDir;
            node.symLink = symLink;
            m_nodes.insert(childRel, node);
        }
    }

    for (const QString &oldChild : oldChildren) {
        if (!newChildren.contains(oldChild))
            eraseSubtree(oldChild);
    }

    Node *node = findNode(relPath);
    if (!node)
        return false;
    node->children = newChildren;
    node->loaded = true;
    return true;
}

void VaultController::reloadRecursive(const QString &relPath)
{
    if (!reloadDirectory(relPath))
        return;
    const Node *node = findNode(relPath);
    if (!node)
        return;
    const QStringList children = node->children;
    for (const QString &childRel : children) {
        const Node *child = findNode(childRel);
        if (child && child->isDir && child->expanded && child->loaded)
            reloadRecursive(childRel);
    }
}

void VaultController::rebuildRows()
{
    QVector<VaultRow> rows;
    std::function<void(const QString &, int)> visit = [&](const QString &relPath, int depth) {
        const auto it = m_nodes.constFind(relPath);
        if (it == m_nodes.constEnd())
            return;
        const QStringList children = it->children;
        for (const QString &childRel : children) {
            const auto childIt = m_nodes.constFind(childRel);
            if (childIt == m_nodes.constEnd())
                continue;
            VaultRow row;
            row.relPath = childRel;
            row.name = childIt->name;
            row.isDir = childIt->isDir;
            row.depth = depth;
            row.expanded = childIt->expanded;
            row.symlink = childIt->symLink;
            rows.append(row);
            if (childIt->isDir && childIt->expanded)
                visit(childRel, depth + 1);
        }
    };
    visit(QString(), 0);
    m_tree->setRows(rows);
    m_tree->setSelected(m_selectedRelPath);
    m_tree->setCutPath(m_clipboardRel, m_clipboardCut);

    if (!m_selectedRelPath.isEmpty() && !m_nodes.contains(m_selectedRelPath)) {
        m_selectedRelPath.clear();
        m_tree->setSelected(QString());
        emit selectionChanged();
    }
}

void VaultController::armWatchers()
{
    QStringList wanted;
    if (isOpen()) {
        wanted.append(m_rootPath);
        const QStringList keys = m_nodes.keys();
        for (const QString &key : keys) {
            if (key.isEmpty())
                continue;
            const Node &node = m_nodes[key];
            if (node.isDir && node.loaded && node.expanded) {
                const QString abs = absForRel(key);
                if (QFileInfo::exists(abs))
                    wanted.append(abs);
            }
        }
    }
    wanted.removeDuplicates();

    const QStringList armed = m_watcher.directories() + m_watcher.files();
    QStringList toRemove;
    for (const QString &path : armed) {
        if (!wanted.contains(path))
            toRemove.append(path);
    }
    if (!toRemove.isEmpty())
        m_watcher.removePaths(toRemove);

    const QStringList stillArmed = m_watcher.directories() + m_watcher.files();
    for (const QString &path : wanted) {
        if (!stillArmed.contains(path) && QFileInfo::exists(path))
            m_watcher.addPath(path);
    }
}

void VaultController::refreshFromWatchers()
{
    if (!isOpen())
        return;
    const QFileInfo rootInfo(m_rootPath);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        setError(QStringLiteral("error.folder_not_found"), m_rootPath);
        return;
    }
    const QVector<VaultRow> before = m_tree->rows();
    reloadRecursive(QString());
    rebuildRows();
    armWatchers();
    const QVector<VaultRow> &after = m_tree->rows();
    bool structureChanged = before.size() != after.size();
    if (!structureChanged) {
        for (int i = 0; i < before.size(); ++i) {
            const VaultRow &a = before.at(i);
            const VaultRow &b = after.at(i);
            if (a.relPath != b.relPath || a.name != b.name || a.isDir != b.isDir
                || a.depth != b.depth || a.expanded != b.expanded
                || a.symlink != b.symlink) {
                structureChanged = true;
                break;
            }
        }
    }
    if (structureChanged)
        emit refreshed();
    else
        emit contentRefreshed();
}

bool VaultController::open(const QString &path)
{
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists() || !info.isDir())
        return false;

    close();

    const QString canonical = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath()
                                                                 : info.canonicalFilePath();
    QString rootError;
    if (!VaultUtils::rememberRootIdentity(canonical, &rootError))
        return false;
    m_rootPath = canonical;

    Node root;
    root.relPath = QString();
    root.name = rootName();
    root.isDir = true;
    root.loaded = true;
    root.expanded = true;
    m_nodes.insert(QString(), root);

    reloadDirectory(QString());
    rebuildRows();
    armWatchers();
    emit rootChanged();
    return true;
}

void VaultController::close()
{
    if (!isOpen() && m_nodes.isEmpty())
        return;

    const QStringList armed = m_watcher.directories() + m_watcher.files();
    if (!armed.isEmpty())
        m_watcher.removePaths(armed);
    m_watchDebounce.stop();

    const bool hadHidden = m_showHidden;
    m_rootPath.clear();
    m_nodes.clear();
    m_selectedRelPath.clear();
    m_showHidden = false;
    m_clipboardRel.clear();
    m_clipboardCut = false;
    const bool hadConflict = conflictActive();
    m_conflict = PendingConflict();
    m_conflictName.clear();
    m_conflictSuggestedName.clear();
    const bool hadDelete = !m_pendingDeleteRel.isEmpty();
    m_pendingDeleteRel.clear();

    m_tree->setRows({});
    m_tree->setSelected(QString());
    m_tree->setCutPath(QString(), false);

    emit rootChanged();
    emit selectionChanged();
    if (hadHidden)
        emit showHiddenChanged();
    emit clipboardChanged();
    if (hadConflict)
        emit conflictChanged();
    if (hadDelete)
        emit pendingDeleteChanged();
}

void VaultController::selectItem(const QString &relPath)
{
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok)
        return;
    if (clean.isEmpty()) {
        clearSelection();
        return;
    }
    if (!m_nodes.contains(clean))
        return;
    if (m_selectedRelPath == clean)
        return;
    m_selectedRelPath = clean;
    m_tree->setSelected(clean);
    emit selectionChanged();
}

void VaultController::clearSelection()
{
    if (m_selectedRelPath.isEmpty())
        return;
    m_selectedRelPath.clear();
    m_tree->setSelected(QString());
    emit selectionChanged();
}

void VaultController::toggleDir(const QString &relPath)
{
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || clean.isEmpty())
        return;
    const auto it = m_nodes.constFind(clean);
    if (it == m_nodes.constEnd() || !it->isDir)
        return;

    const bool expand = !it->expanded;
    if (expand && !reloadDirectory(clean))
        return;
    Node *node = findNode(clean);
    if (!node)
        return;
    node->expanded = expand;
    rebuildRows();
    armWatchers();
}

bool VaultController::isExpanded(const QString &relPath) const
{
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || clean.isEmpty())
        return false;
    const auto it = m_nodes.constFind(clean);
    return it != m_nodes.constEnd() && it->isDir && it->expanded;
}

bool VaultController::isDir(const QString &relPath) const
{
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || clean.isEmpty())
        return false;
    const auto it = m_nodes.constFind(clean);
    return it != m_nodes.constEnd() && it->isDir;
}

void VaultController::refresh()
{
    if (!isOpen())
        return;
    const QFileInfo rootInfo(m_rootPath);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        setError(QStringLiteral("error.folder_not_found"), m_rootPath);
        return;
    }
    reloadRecursive(QString());
    rebuildRows();
    armWatchers();
    emit refreshed();
}

void VaultController::toggleHidden()
{
    if (!isOpen())
        return;
    m_showHidden = !m_showHidden;
    emit showHiddenChanged();
    reloadRecursive(QString());
    rebuildRows();
    armWatchers();
}

bool VaultController::nameTaken(const QString &destDirRel, const QString &name) const
{
    bool ok = false;
    const QString dirAbs = destDirAbs(destDirRel, &ok);
    if (!ok || !VaultUtils::isValidName(name))
        return false;
    return VaultUtils::entryExists(dirAbs + QLatin1Char('/') + name);
}

void VaultController::appendFolderChoices(const QString &dirRel, int depth, const QString &excludeRel,
                                          QSet<QString> &ancestors, QVariantList &out) const
{
    if (depth > 64 || out.size() >= 10000)
        return;
    QVector<VaultUtils::DirEntry> entries;
    if (!readChildren(dirRel, &entries))
        return;

    for (const VaultUtils::DirEntry &entry : entries) {
        if (!entry.isDir || entry.isSymlink)
            continue;
        const QString childRel = dirRel.isEmpty() ? entry.name
                                                  : dirRel + QLatin1Char('/') + entry.name;
        if (!excludeRel.isEmpty()
            && (childRel == excludeRel || childRel.startsWith(excludeRel + QLatin1Char('/'))))
            continue;
        if (ancestors.contains(childRel))
            continue;

        QVariantMap item;
        item.insert(QStringLiteral("relPath"), childRel);
        item.insert(QStringLiteral("name"), entry.name);
        item.insert(QStringLiteral("depth"), depth);
        out.append(item);

        QSet<QString> next = ancestors;
        next.insert(childRel);
        appendFolderChoices(childRel, depth + 1, excludeRel, next, out);
    }
}

QVariantList VaultController::folderChoices(const QString &excludeRelPath) const
{
    QVariantList out;
    if (!isOpen())
        return out;

    bool ok = false;
    const QString exclude = VaultUtils::cleanRelPath(excludeRelPath, &ok);

    QVariantMap root;
    root.insert(QStringLiteral("relPath"), QString());
    root.insert(QStringLiteral("name"), rootName());
    root.insert(QStringLiteral("depth"), 0);
    out.append(root);

    QSet<QString> ancestors;
    ancestors.insert(m_rootPath);
    appendFolderChoices(QString(), 1, ok ? exclude : QString(), ancestors, out);
    return out;
}

void VaultController::setError(const QString &key, const QString &detail)
{
    emit errorOccurred(key, detail);
}

int VaultController::createFile(const QString &parentRelPath, const QString &name)
{
    return createFileWithContent(parentRelPath, name, QByteArray());
}

int VaultController::createFileWithContent(const QString &parentRelPath, const QString &name,
                                           const QByteArray &content)
{
    if (!isOpen())
        return 2;
    bool ok = false;
    const QString parent = VaultUtils::cleanRelPath(parentRelPath, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString trimmed = name.trimmed();
    if (!VaultUtils::isValidName(trimmed)) {
        setError(QStringLiteral("error.vault.invalid_name"));
        return 2;
    }
    const QString dirAbs = dirAbsForNewChild(parent, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    if (!m_nodes.contains(parent)) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString dest = dirAbs + QLatin1Char('/') + trimmed;
    if (VaultUtils::entryExists(dest)) {
        setError(QStringLiteral("error.vault.name_exists"), trimmed);
        return 2;
    }
    QString writeError;
    if (!VaultUtils::writeNewFileNoFollow(dirAbs, trimmed, content, &writeError)) {
        if (VaultUtils::entryExists(dest))
            setError(QStringLiteral("error.vault.name_exists"), trimmed);
        else
            setError(QStringLiteral("error.vault.create_failed"), writeError);
        return 2;
    }

    const QString newRel = parent.isEmpty() ? trimmed : parent + QLatin1Char('/') + trimmed;
    reloadDirectory(parent);
    rebuildRows();
    armWatchers();
    selectItem(newRel);
    emit refreshed();
    return 0;
}

int VaultController::createFolder(const QString &parentRelPath, const QString &name)
{
    if (!isOpen())
        return 2;
    bool ok = false;
    const QString parent = VaultUtils::cleanRelPath(parentRelPath, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString trimmed = name.trimmed();
    if (!VaultUtils::isValidName(trimmed)) {
        setError(QStringLiteral("error.vault.invalid_name"));
        return 2;
    }
    const QString dirAbs = dirAbsForNewChild(parent, &ok);
    if (!ok || !m_nodes.contains(parent)) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString dest = dirAbs + QLatin1Char('/') + trimmed;
    if (VaultUtils::entryExists(dest)) {
        setError(QStringLiteral("error.vault.name_exists"), trimmed);
        return 2;
    }
    QString mkdirError;
    if (!VaultUtils::mkdirNoFollow(dirAbs, trimmed, &mkdirError)) {
        if (VaultUtils::entryExists(dest))
            setError(QStringLiteral("error.vault.name_exists"), trimmed);
        else
            setError(QStringLiteral("error.vault.create_failed"), trimmed);
        return 2;
    }

    const QString newRel = parent.isEmpty() ? trimmed : parent + QLatin1Char('/') + trimmed;
    reloadDirectory(parent);
    rebuildRows();
    armWatchers();
    selectItem(newRel);
    emit refreshed();
    return 0;
}

void VaultController::combineRelAfterMove(const QString &oldRel, const QString &newRel)
{
    auto replacePrefix = [&oldRel, &newRel](QString &value) {
        if (value.isEmpty())
            return false;
        if (value == oldRel) {
            value = newRel;
            return true;
        }
        if (value.startsWith(oldRel + QLatin1Char('/'))) {
            value = newRel + value.mid(oldRel.size());
            return true;
        }
        return false;
    };

    const bool selectedChanged = replacePrefix(m_selectedRelPath);
    const bool clipChanged = replacePrefix(m_clipboardRel);
    if (clipChanged) {
        m_tree->setCutPath(m_clipboardRel, m_clipboardCut);
        emit clipboardChanged();
    }
    if (selectedChanged) {
        m_tree->setSelected(m_selectedRelPath);
        emit selectionChanged();
    }
}

int VaultController::renameItem(const QString &relPath, const QString &newName)
{
    if (!isOpen())
        return 2;
    QString rel;
    QString oldAbs;
    if (!resolveNoSymlink(relPath, false, &rel, &oldAbs) || rel.isEmpty()) {
        setError(QStringLiteral("error.vault.rename_failed"));
        return 2;
    }
    struct stat st{};
    if (!VaultUtils::lstatPath(oldAbs, &st) || S_ISLNK(st.st_mode)) {
        setError(QStringLiteral("error.vault.rename_failed"));
        return 2;
    }
    const QString trimmed = newName.trimmed();
    if (!VaultUtils::isValidName(trimmed)) {
        setError(QStringLiteral("error.vault.invalid_name"));
        return 2;
    }
    const QString oldName = QFileInfo(rel).fileName();
    if (trimmed == oldName)
        return 0;

    bool ok = false;
    const QString parent = parentRel(rel);
    const QString dirAbs = destDirAbs(parent, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString newAbs = dirAbs + QLatin1Char('/') + trimmed;
    if (VaultUtils::entryExists(newAbs)) {
        setError(QStringLiteral("error.vault.name_exists"), trimmed);
        return 2;
    }
    QString moveError;
    if (!VaultUtils::moveEntry(oldAbs, newAbs, &moveError)) {
        if (VaultUtils::entryExists(newAbs))
            setError(QStringLiteral("error.vault.name_exists"), trimmed);
        else
            setError(QStringLiteral("error.vault.rename_failed"), oldName);
        return 2;
    }

    const QString newRel = parent.isEmpty() ? trimmed : parent + QLatin1Char('/') + trimmed;
    combineRelAfterMove(rel, newRel);
    reloadDirectory(parent);
    rebuildRows();
    armWatchers();
    emit pathMoved(oldAbs, newAbs);
    return 0;
}

int VaultController::duplicateItem(const QString &relPath)
{
    if (!isOpen())
        return 2;
    QString rel;
    QString srcAbs;
    if (!resolveNoSymlink(relPath, false, &rel, &srcAbs) || rel.isEmpty()) {
        setError(QStringLiteral("error.vault.copy_failed"));
        return 2;
    }
    struct stat st{};
    if (!VaultUtils::lstatPath(srcAbs, &st) || S_ISLNK(st.st_mode)
        || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) {
        setError(QStringLiteral("error.vault.copy_failed"));
        return 2;
    }
    const QFileInfo info(srcAbs);
    const QString name = info.fileName();
    const bool isDir = S_ISDIR(st.st_mode);
    const QString parent = parentRel(rel);
    bool ok = false;
    const QString dirAbs = destDirAbs(parent, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString newName = VaultUtils::duplicateName(dirAbs, name, isDir);
    const QString destAbs = dirAbs + QLatin1Char('/') + newName;
    QString error;
    if (!VaultUtils::copyEntry(srcAbs, destAbs, &error)) {
        setError(QStringLiteral("error.vault.copy_failed"), error);
        return 2;
    }
    const QString newRel = parent.isEmpty() ? newName : parent + QLatin1Char('/') + newName;
    reloadDirectory(parent);
    rebuildRows();
    armWatchers();
    selectItem(newRel);
    emit refreshed();
    return 0;
}

void VaultController::copyItem(const QString &relPath)
{
    bool ok = false;
    const QString rel = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || rel.isEmpty() || !m_nodes.contains(rel))
        return;
    m_clipboardRel = rel;
    m_clipboardCut = false;
    m_tree->setCutPath(rel, false);
    const QString abs = absolutePath(rel);
    if (!abs.isEmpty()) {
        if (QClipboard *clipboard = QGuiApplication::clipboard()) {
            QMimeData *mime = new QMimeData;
            mime->setUrls({QUrl::fromLocalFile(abs)});
            mime->setText(abs);
            clipboard->setMimeData(mime);
        }
    }
    emit clipboardChanged();
}

void VaultController::cutItem(const QString &relPath)
{
    bool ok = false;
    const QString rel = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || rel.isEmpty() || !m_nodes.contains(rel))
        return;
    m_clipboardRel = rel;
    m_clipboardCut = true;
    m_tree->setCutPath(rel, true);
    const QString abs = absolutePath(rel);
    if (!abs.isEmpty()) {
        if (QClipboard *clipboard = QGuiApplication::clipboard()) {
            QMimeData *mime = new QMimeData;
            mime->setUrls({QUrl::fromLocalFile(abs)});
            mime->setText(abs);
            clipboard->setMimeData(mime);
        }
    }
    emit clipboardChanged();
}

void VaultController::clearClipboard()
{
    if (m_clipboardRel.isEmpty() && !m_clipboardCut)
        return;
    m_clipboardRel.clear();
    m_clipboardCut = false;
    m_tree->setCutPath(QString(), false);
    emit clipboardChanged();
}

void VaultController::setConflict(const PendingConflict &pending, const QString &name)
{
    m_conflict = pending;
    m_conflictName = name;
    bool ok = false;
    const QString destAbs = destDirAbs(pending.destDirRel, &ok);
    m_conflictSuggestedName = ok ? VaultUtils::suggestFreeName(destAbs, name)
                                 : VaultUtils::suggestFreeName(QString(), name);
    emit conflictChanged();
}

void VaultController::clearConflict()
{
    if (m_conflict.kind == ConflictKind::None)
        return;
    m_conflict = PendingConflict();
    m_conflictName.clear();
    m_conflictSuggestedName.clear();
    emit conflictChanged();
}

int VaultController::saveImageBytes(const QString &destDirRel,
                                    const QString &suggestedName,
                                    const QByteArray &bytes,
                                    const QString &extension)
{
    return saveImageBytesToDir(destDirRel, suggestedName, bytes, extension, nullptr);
}

int VaultController::saveImageBytesToDir(const QString &destDirRel,
                                         const QString &suggestedName,
                                         const QByteArray &bytes,
                                         const QString &extension,
                                         QString *savedRel)
{
    if (savedRel)
        savedRel->clear();
    if (!isOpen())
        return 2;
    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(destDirRel, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString dirAbs = destDirAbs(dest, &ok);
    if (!ok || dirAbs.isEmpty()) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    QString ext = extension.trimmed().toLower();
    if (ext.isEmpty())
        ext = ImageUtils::canonicalExtensionForName(suggestedName);
    if (!ImageUtils::isImageName(QStringLiteral("x.") + ext)) {
        setError(QStringLiteral("image.error.unsupported"));
        return 2;
    }
    const QString extCanonical = ImageUtils::canonicalExtensionForName(QStringLiteral("x.") + ext);
    const QString cleanName = ImageUtils::sanitizeImageFileName(suggestedName, extCanonical);
    const QString cleanExt = ImageUtils::canonicalExtensionForName(cleanName);
    if (cleanExt.isEmpty()) {
        setError(QStringLiteral("image.error.unsupported"));
        return 2;
    }
    if (bytes.size() > ImageUtils::MaxImageFileBytes) {
        setError(QStringLiteral("image.error.too_large_file"));
        return 2;
    }
    QString probeKey;
    QString probeDetail;
    if (!ImageUtils::probeImage(bytes, cleanExt, false, &probeKey, &probeDetail)) {
        setError(probeKey.isEmpty() ? QStringLiteral("image.error.invalid") : probeKey,
                 probeDetail);
        return 2;
    }

    QString base = cleanName;
    const int dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot > 0)
        base = base.left(dot);
    QString savedName;
    for (int suffix = 0; suffix < 10000; ++suffix) {
        const QString candidate = ImageUtils::makeImageFileNameCandidate(base, suffix, cleanExt);
        if (!VaultUtils::isValidName(candidate))
            continue;
        QString writeError;
        errno = 0;
        if (VaultUtils::writeNewFileAtomicNoFollow(dirAbs, candidate, bytes, &writeError)) {
            savedName = candidate;
            break;
        }
        const QString destPath = dirAbs + QLatin1Char('/') + candidate;
        if (VaultUtils::entryExists(destPath) || errno == EEXIST)
            continue;
        setError(QStringLiteral("error.vault.create_failed"), writeError);
        return 2;
    }
    if (savedName.isEmpty()) {
        setError(QStringLiteral("error.vault.name_exists"), cleanName);
        return 2;
    }
    const QString rel = dest.isEmpty() ? savedName : dest + QLatin1Char('/') + savedName;
    if (savedRel)
        *savedRel = rel;
    reloadDirectory(dest);
    rebuildRows();
    armWatchers();
    selectItem(rel);
    emit imageSaved(rel, savedName);
    emit refreshed();
    return 0;
}

int VaultController::saveImageFromAbsolute(const QString &absPath,
                                           const QString &destDirRel,
                                           QString *savedRel)
{
    if (savedRel)
        savedRel->clear();
    if (!isOpen())
        return 2;
    const QString ext = ImageUtils::canonicalExtensionForName(absPath);
    if (ext.isEmpty()) {
        setError(QStringLiteral("image.error.unsupported"));
        return 2;
    }
    QByteArray bytes;
    QString error;
    if (!VaultUtils::readAbsoluteNoFollow(absPath, ImageUtils::MaxImageFileBytes, &bytes, &error)) {
        if (error.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive))
            setError(QStringLiteral("image.error.security"));
        else if (error.contains(QStringLiteral("too large"), Qt::CaseInsensitive))
            setError(QStringLiteral("image.error.too_large_file"));
        else if (!QFileInfo::exists(absPath))
            setError(QStringLiteral("image.error.not_found"));
        else
            setError(QStringLiteral("image.error.invalid"), error);
        return 2;
    }
    const QString name = QFileInfo(absPath).fileName();
    return saveImageBytesToDir(destDirRel, name, bytes, ext, savedRel);
}

bool VaultController::clipboardHasImage() const
{
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return false;
    const QMimeData *mime = clipboard->mimeData();
    if (mime && mime->hasUrls()) {
        for (const QUrl &url : mime->urls()) {
            if (url.isLocalFile() && ImageUtils::isImageName(url.toLocalFile()))
                return true;
        }
    }
    return mime && mime->hasImage();
}

int VaultController::pasteImageFromClipboard(const QString &destDirRel, QString *savedRel)
{
    if (savedRel)
        savedRel->clear();
    if (!isOpen())
        return 2;
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        setError(QStringLiteral("error.vault.clipboard_empty"));
        return 2;
    }
    const QMimeData *mime = clipboard->mimeData();
    if (mime && mime->hasUrls()) {
        QString lastRel;
        int savedCount = 0;
        for (const QUrl &url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString path = QDir::cleanPath(QFileInfo(url.toLocalFile()).absoluteFilePath());
            if (!ImageUtils::isImageName(path))
                continue;
            QString rel;
            if (saveImageFromAbsolute(path, destDirRel, &rel) != 0)
                return 2;
            lastRel = rel;
            ++savedCount;
        }
        if (savedCount > 0) {
            if (savedRel)
                *savedRel = lastRel;
            return 0;
        }
    }
    const QImage image = clipboard->image();
    if (image.isNull()) {
        setError(QStringLiteral("error.vault.clipboard_empty"));
        return 2;
    }
    const qint64 pixels = static_cast<qint64>(image.width()) * image.height();
    if (pixels <= 0 || pixels > ImageUtils::MaxDecodePixels) {
        setError(QStringLiteral("image.error.too_large_pixels"));
        return 2;
    }
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        setError(QStringLiteral("image.error.invalid"));
        return 2;
    }
    buffer.close();
    if (png.size() > ImageUtils::MaxImageFileBytes) {
        setError(QStringLiteral("image.error.too_large_file"));
        return 2;
    }
    return saveImageBytesToDir(destDirRel, QStringLiteral("image.png"), png,
                               QStringLiteral("png"), savedRel);
}

int VaultController::pasteInto(const QString &destDirRel)
{
    if (!isOpen())
        return 2;
    if (m_clipboardRel.isEmpty()) {
        QString saved;
        if (pasteImageFromClipboard(destDirRel, &saved) == 0)
            return 0;
        return 2;
    }
    QString sourceRel;
    QString sourceAbs;
    if (!resolveNoSymlink(m_clipboardRel, false, &sourceRel, &sourceAbs)) {
        clearClipboard();
        setError(QStringLiteral("error.vault.source_missing"));
        return 2;
    }
    struct stat srcSt{};
    if (!VaultUtils::lstatPath(sourceAbs, &srcSt) || S_ISLNK(srcSt.st_mode)) {
        setError(QStringLiteral("error.vault.source_missing"));
        return 2;
    }
    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(destDirRel, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString destAbsDir = destDirAbs(dest, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const bool cut = m_clipboardCut;
    const bool sourceIsDir = S_ISDIR(srcSt.st_mode);
    const QString sourceParent = parentRel(sourceRel);
    if (cut && dest == sourceParent) {
        clearClipboard();
        return 0;
    }
    if (sourceIsDir && (dest == sourceRel || dest.startsWith(sourceRel + QLatin1Char('/')))) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }

    PendingConflict pending;
    pending.kind = ConflictKind::Paste;
    pending.sourceRel = sourceRel;
    pending.cut = cut;
    pending.destDirRel = dest;

    const QString name = QFileInfo(sourceAbs).fileName();
    const QString destAbs = destAbsDir + QLatin1Char('/') + name;
    if (VaultUtils::entryExists(destAbs)) {
        setConflict(pending, name);
        return 1;
    }
    return executePending(pending, QString(), false);
}

int VaultController::moveItem(const QString &relPath, const QString &destDirRel)
{
    if (!isOpen())
        return 2;
    QString rel;
    QString sourceAbs;
    if (!resolveNoSymlink(relPath, false, &rel, &sourceAbs) || rel.isEmpty()) {
        setError(QStringLiteral("error.vault.move_failed"));
        return 2;
    }
    struct stat st{};
    if (!VaultUtils::lstatPath(sourceAbs, &st) || S_ISLNK(st.st_mode)) {
        setError(QStringLiteral("error.vault.move_failed"));
        return 2;
    }
    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(destDirRel, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString destAbsDir = destDirAbs(dest, &ok);
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    if (dest == parentRel(rel))
        return 0;

    const QFileInfo sourceInfo(sourceAbs);
    const bool sourceIsDir = S_ISDIR(st.st_mode);
    const QString sourceName = sourceInfo.fileName();
    if (sourceIsDir && (dest == rel || dest.startsWith(rel + QLatin1Char('/')))) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }

    PendingConflict pending;
    pending.kind = ConflictKind::Move;
    pending.sourceRel = rel;
    pending.destDirRel = dest;

    const QString name = sourceName;
    if (VaultUtils::entryExists(destAbsDir + QLatin1Char('/') + name)) {
        setConflict(pending, name);
        return 1;
    }
    return executePending(pending, QString(), false);
}

int VaultController::importUrls(const QVariantList &urls, const QString &destDirRel)
{
    if (!isOpen())
        return 2;
    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(destDirRel, &ok);
    const QString destAbsDir = ok ? destDirAbs(dest, &ok) : QString();
    if (!ok || destAbsDir.isEmpty()) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }

    QStringList paths;
    int savedImages = 0;
    for (const QVariant &value : urls) {
        QUrl url = value.toUrl();
        if (!url.isValid() || !url.isLocalFile()) {
            const QString text = value.toString();
            if (text.startsWith(QStringLiteral("file://")))
                url = QUrl(text);
            else
                continue;
        }
        if (!url.isLocalFile())
            continue;
        const QString local = url.toLocalFile();
        const QString absolute = QDir::cleanPath(QFileInfo(local).absoluteFilePath());
        struct stat st{};
        if (!VaultUtils::lstatPath(absolute, &st) || S_ISLNK(st.st_mode)
            || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)))
            continue;
        if (S_ISREG(st.st_mode) && ImageUtils::isImageName(absolute)) {
            if (saveImageFromAbsolute(absolute, dest) != 0)
                return 2;
            ++savedImages;
            continue;
        }
        paths.append(absolute);
    }
    if (paths.isEmpty())
        return savedImages > 0 ? 0 : 0;

    PendingConflict pending;
    pending.kind = ConflictKind::Import;
    pending.destDirRel = dest;
    pending.importPending = paths;
    return continueImport(pending, QString(), false);
}

int VaultController::continueImport(PendingConflict pending, const QString &targetName, bool replaceFirst)
{
    QStringList remaining = pending.importPending;
    QString overrideName = targetName;
    bool replace = replaceFirst;

    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(pending.destDirRel, &ok);
    const QString destAbsDir = ok ? destDirAbs(dest, &ok) : QString();
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }
    const QString destCanonical = QFileInfo(destAbsDir).canonicalFilePath();

    QString lastRel;
    while (!remaining.isEmpty()) {
        const QString srcAbs = remaining.first();
        struct stat srcSt{};
        if (!VaultUtils::lstatPath(srcAbs, &srcSt) || S_ISLNK(srcSt.st_mode)
            || (!S_ISDIR(srcSt.st_mode) && !S_ISREG(srcSt.st_mode))) {
            remaining.removeFirst();
            overrideName.clear();
            replace = false;
            continue;
        }

        const QFileInfo srcInfo(srcAbs);
        const QString srcParentCanonical = QFileInfo(srcInfo.absolutePath()).canonicalFilePath();
        if (!srcParentCanonical.isEmpty() && srcParentCanonical == destCanonical) {
            remaining.removeFirst();
            overrideName.clear();
            replace = false;
            continue;
        }

        const QString name = !overrideName.isEmpty() ? overrideName : srcInfo.fileName();
        if (!VaultUtils::isValidName(name)) {
            setError(QStringLiteral("error.vault.invalid_name"));
            return 2;
        }
        const QString destAbs = destAbsDir + QLatin1Char('/') + name;

        if (S_ISDIR(srcSt.st_mode)) {
            const QString srcCanonical = srcInfo.canonicalFilePath();
            if (!srcCanonical.isEmpty()
                && (destCanonical == srcCanonical
                    || destCanonical.startsWith(srcCanonical + QLatin1Char('/')))) {
                setError(QStringLiteral("error.vault.invalid_target"));
                return 2;
            }
        }

        if (VaultUtils::entryExists(destAbs) && !replace) {
            PendingConflict next = pending;
            next.importPending = remaining;
            setConflict(next, name);
            return 1;
        }
        if (replace && VaultUtils::entryExists(destAbs)) {
            QString removeError;
            if (!VaultUtils::removeEntry(destAbs, &removeError)) {
                setError(QStringLiteral("error.vault.replace_failed"), removeError);
                return 2;
            }
        }

        QString copyError;
        if (!VaultUtils::copyEntry(srcAbs, destAbs, &copyError)) {
            setError(QStringLiteral("error.vault.copy_failed"), copyError);
            return 2;
        }

        lastRel = dest.isEmpty() ? name : dest + QLatin1Char('/') + name;
        remaining.removeFirst();
        overrideName.clear();
        replace = false;
    }

    reloadDirectory(dest);
    rebuildRows();
    armWatchers();
    if (!lastRel.isEmpty())
        selectItem(lastRel);
    return 0;
}

int VaultController::executePending(PendingConflict pending, const QString &targetName, bool replaceFirst)
{
    if (pending.kind == ConflictKind::Import)
        return continueImport(pending, targetName, replaceFirst);

    QString sourceRel;
    QString srcAbs;
    if (!resolveNoSymlink(pending.sourceRel, false, &sourceRel, &srcAbs)
        || sourceRel.isEmpty()) {
        setError(QStringLiteral("error.vault.source_missing"));
        return 2;
    }
    struct stat srcSt{};
    if (!VaultUtils::lstatPath(srcAbs, &srcSt) || S_ISLNK(srcSt.st_mode)) {
        setError(QStringLiteral("error.vault.source_missing"));
        return 2;
    }

    bool ok = false;
    const QString dest = VaultUtils::cleanRelPath(pending.destDirRel, &ok);
    const QString destAbsDir = ok ? destDirAbs(dest, &ok) : QString();
    if (!ok) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }

    QString name = targetName.trimmed();
    if (name.isEmpty())
        name = QFileInfo(srcAbs).fileName();
    if (!VaultUtils::isValidName(name)) {
        setError(QStringLiteral("error.vault.invalid_name"));
        return 2;
    }

    const QString destAbs = destAbsDir + QLatin1Char('/') + name;
    if (VaultUtils::entryExists(destAbs)) {
        if (replaceFirst) {
            QString removeError;
            if (!VaultUtils::removeEntry(destAbs, &removeError)) {
                setError(QStringLiteral("error.vault.replace_failed"), removeError);
                return 2;
            }
        } else {
            setConflict(pending, name);
            return 1;
        }
    }

    const bool move = pending.kind == ConflictKind::Move
                      || (pending.kind == ConflictKind::Paste && pending.cut);
    QString error;
    if (move) {
        if (!VaultUtils::moveEntry(srcAbs, destAbs, &error)) {
            setError(QStringLiteral("error.vault.move_failed"), error);
            return 2;
        }
    } else {
        if (!VaultUtils::copyEntry(srcAbs, destAbs, &error)) {
            setError(QStringLiteral("error.vault.copy_failed"), error);
            return 2;
        }
    }

    const QString newRel = dest.isEmpty() ? name : dest + QLatin1Char('/') + name;
    if (move) {
        combineRelAfterMove(sourceRel, newRel);
        reloadDirectory(parentRel(sourceRel));
        reloadDirectory(dest);
        rebuildRows();
        emit pathMoved(srcAbs, destAbs);
        if (pending.kind == ConflictKind::Paste)
            clearClipboard();
    } else {
        reloadDirectory(dest);
        rebuildRows();
    }
    armWatchers();
    selectItem(newRel);
    return 0;
}

int VaultController::resolveConflict(int decision, const QString &newName)
{
    if (!conflictActive())
        return 0;

    const PendingConflict pending = m_conflict;
    const QString existingName = m_conflictName;

    if (decision == 0) {
        clearConflict();
        return 0;
    }

    QString target;
    if (decision == 2) {
        target = newName.trimmed();
        if (target.isEmpty())
            target = m_conflictSuggestedName;
        if (!VaultUtils::isValidName(target)) {
            setError(QStringLiteral("error.vault.invalid_name"));
            return 2;
        }
        if (nameTaken(pending.destDirRel, target)) {
            setError(QStringLiteral("error.vault.name_exists"), target);
            return 2;
        }
    } else if (decision != 1) {
        setError(QStringLiteral("error.vault.invalid_target"));
        return 2;
    }

    clearConflict();
    if (decision == 1)
        return executePending(pending, existingName, true);
    return executePending(pending, target, false);
}

void VaultController::afterRemoved(const QString &absPath, const QString &relPath)
{
    if (m_clipboardRel == relPath || m_clipboardRel.startsWith(relPath + QLatin1Char('/')))
        clearClipboard();

    emit pathRemoved(absPath);
    reloadDirectory(parentRel(relPath));
    rebuildRows();
    armWatchers();
}

int VaultController::removeItem(const QString &relPath)
{
    if (!isOpen())
        return 2;
    QString rel;
    QString abs;
    if (!resolveNoSymlink(relPath, false, &rel, &abs) || rel.isEmpty()
        || !m_nodes.contains(rel)) {
        setError(QStringLiteral("error.vault.delete_failed"));
        return 2;
    }
    struct stat st{};
    if (!VaultUtils::lstatPath(abs, &st) || S_ISLNK(st.st_mode)) {
        setError(QStringLiteral("error.vault.delete_failed"));
        return 2;
    }

    QString error;
    if (VaultUtils::trashEntry(abs, &error)) {
        afterRemoved(abs, rel);
        return 0;
    }
    m_pendingDeleteRel = rel;
    emit pendingDeleteChanged();
    return 1;
}

int VaultController::confirmPermanentDelete()
{
    if (m_pendingDeleteRel.isEmpty())
        return 0;
    QString rel;
    QString abs;
    if (!resolveNoSymlink(m_pendingDeleteRel, false, &rel, &abs)) {
        m_pendingDeleteRel.clear();
        emit pendingDeleteChanged();
        setError(QStringLiteral("error.vault.delete_failed"));
        return 2;
    }
    struct stat st{};
    if (!VaultUtils::lstatPath(abs, &st) || S_ISLNK(st.st_mode)) {
        m_pendingDeleteRel.clear();
        emit pendingDeleteChanged();
        setError(QStringLiteral("error.vault.delete_failed"));
        return 2;
    }
    m_pendingDeleteRel.clear();
    emit pendingDeleteChanged();

    QString error;
    if (!VaultUtils::removeEntry(abs, &error)) {
        setError(QStringLiteral("error.vault.delete_failed"), error);
        return 2;
    }
    afterRemoved(abs, rel);
    return 0;
}

void VaultController::cancelDelete()
{
    if (m_pendingDeleteRel.isEmpty())
        return;
    m_pendingDeleteRel.clear();
    emit pendingDeleteChanged();
}
