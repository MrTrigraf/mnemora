#include "vaulttreemodel.h"

VaultTreeModel::VaultTreeModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int VaultTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return m_rows.size();
}

QVariant VaultTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const VaultRow &row = m_rows.at(index.row());
    switch (role) {
    case NameRole: return row.name;
    case RelPathRole: return row.relPath;
    case IsDirRole: return row.isDir;
    case DepthRole: return row.depth;
    case ExpandedRole: return row.expanded;
    case SelectedRole: return !m_selectedRelPath.isEmpty() && row.relPath == m_selectedRelPath;
    case CutRole: return !m_cutRelPath.isEmpty() && row.relPath == m_cutRelPath;
    case SymlinkRole: return row.symlink;
    default: return {};
    }
}

QHash<int, QByteArray> VaultTreeModel::roleNames() const
{
    return {
        {NameRole, QByteArrayLiteral("name")},
        {RelPathRole, QByteArrayLiteral("relPath")},
        {IsDirRole, QByteArrayLiteral("isDir")},
        {DepthRole, QByteArrayLiteral("depth")},
        {ExpandedRole, QByteArrayLiteral("expanded")},
        {SelectedRole, QByteArrayLiteral("selected")},
        {CutRole, QByteArrayLiteral("cut")},
        {SymlinkRole, QByteArrayLiteral("symlink")}
    };
}

void VaultTreeModel::setRows(const QVector<VaultRow> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

QString VaultTreeModel::relPathAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return {};
    return m_rows.at(row).relPath;
}

QString VaultTreeModel::nameAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return {};
    return m_rows.at(row).name;
}

int VaultTreeModel::rowOfRelPath(const QString &relPath) const
{
    return rowForRelPath(relPath);
}

int VaultTreeModel::rowForRelPath(const QString &relPath) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).relPath == relPath)
            return i;
    }
    return -1;
}

void VaultTreeModel::setSelected(const QString &relPath)
{
    if (m_selectedRelPath == relPath)
        return;
    const int oldRow = rowForRelPath(m_selectedRelPath);
    m_selectedRelPath = relPath;
    const int newRow = rowForRelPath(relPath);
    if (oldRow >= 0)
        emit dataChanged(index(oldRow), index(oldRow), {SelectedRole});
    if (newRow >= 0)
        emit dataChanged(index(newRow), index(newRow), {SelectedRole});
}

void VaultTreeModel::setCutPath(const QString &relPath, bool active)
{
    const QString next = active ? relPath : QString();
    if (m_cutRelPath == next)
        return;
    const int oldRow = rowForRelPath(m_cutRelPath);
    m_cutRelPath = next;
    const int newRow = rowForRelPath(next);
    if (oldRow >= 0)
        emit dataChanged(index(oldRow), index(oldRow), {CutRole});
    if (newRow >= 0)
        emit dataChanged(index(newRow), index(newRow), {CutRole});
}
