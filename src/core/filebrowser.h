#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

class FileBrowser : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY pathChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY pathChanged)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY pathChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY pathChanged)
    Q_PROPERTY(QVariantList breadcrumbs READ breadcrumbs NOTIFY pathChanged)
    Q_PROPERTY(QVariantList places READ places NOTIFY pathChanged)

public:
    explicit FileBrowser(QObject *parent = nullptr);

    QString currentPath() const { return m_currentPath; }
    QString currentName() const;
    QVariantList entries() const { return m_entries; }
    QVariantList columns() const { return m_columns; }
    QVariantList breadcrumbs() const { return m_breadcrumbs; }
    QVariantList places() const { return m_places; }

    Q_INVOKABLE bool setPath(const QString &path);
    Q_INVOKABLE void goUp();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString createFolder(const QString &name);

signals:
    void pathChanged();

private:
    void rebuild();
    void rebuildPlaces();
    QVariantList readEntries(const QString &path) const;

    QString m_currentPath;
    QVariantList m_entries;
    QVariantList m_columns;
    QVariantList m_breadcrumbs;
    QVariantList m_places;
};
