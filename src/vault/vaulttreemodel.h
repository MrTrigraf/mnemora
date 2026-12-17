#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVector>

struct VaultRow {
    QString relPath;
    QString name;
    bool isDir = false;
    int depth = 0;
    bool expanded = false;
    bool symlink = false;
};

class VaultTreeModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        RelPathRole,
        IsDirRole,
        DepthRole,
        ExpandedRole,
        SelectedRole,
        CutRole,
        SymlinkRole
    };

    explicit VaultTreeModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setRows(const QVector<VaultRow> &rows);
    QString relPathAt(int row) const;
    void setSelected(const QString &relPath);
    void setCutPath(const QString &relPath, bool active);

private:
    int rowForRelPath(const QString &relPath) const;

    QVector<VaultRow> m_rows;
    QString m_selectedRelPath;
    QString m_cutRelPath;
};
