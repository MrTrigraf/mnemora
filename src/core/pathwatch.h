#pragma once

#include <QFileInfo>
#include <QString>

// Nearest existing file or directory at or above path. Empty when no ancestor
// exists, which on a normal system means the filesystem root is unreachable.
inline QString nearestExistingAncestor(QString path)
{
    while (!path.isEmpty() && !QFileInfo::exists(path)) {
        const QString parent = QFileInfo(path).absolutePath();
        if (parent == path)
            return {};
        path = parent;
    }
    return path;
}
