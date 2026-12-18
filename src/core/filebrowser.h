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
    Q_PROPERTY(QString errorKey READ errorKey NOTIFY errorChanged)
    Q_PROPERTY(QString previewPath READ previewPath NOTIFY previewChanged)
    Q_PROPERTY(QVariantList previewEntries READ previewEntries NOTIFY previewChanged)
    Q_PROPERTY(QString previewErrorKey READ previewErrorKey NOTIFY previewChanged)

public:
    explicit FileBrowser(QObject *parent = nullptr);

    QString currentPath() const { return m_currentPath; }
    QString currentName() const;
    QVariantList entries() const { return m_entries; }
    QVariantList columns() const { return m_columns; }
    QVariantList breadcrumbs() const { return m_breadcrumbs; }
    QVariantList places() const { return m_places; }
    QString errorKey() const { return m_errorKey; }
    QString previewPath() const { return m_previewPath; }
    QVariantList previewEntries() const { return m_previewEntries; }
    QString previewErrorKey() const { return m_previewErrorKey; }

    Q_INVOKABLE bool setPath(const QString &path);
    Q_INVOKABLE bool goTyped(const QString &text);
    Q_INVOKABLE QString takeTypedSelection();
    Q_INVOKABLE void goUp();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setPreviewPath(const QString &path);
    Q_INVOKABLE QString createFolder(const QString &name);

signals:
    void pathChanged();
    void previewChanged();
    void errorChanged();

private:
    void setErrorKey(const QString &key);
    void rebuild();
    void rebuildPlaces();
    void clearPreview();
    void refreshPreview();
    QVariantList readEntries(const QString &path) const;

    QString m_currentPath;
    QVariantList m_entries;
    QVariantList m_columns;
    QVariantList m_breadcrumbs;
    QVariantList m_places;
    QString m_errorKey;
    QString m_previewPath;
    QVariantList m_previewEntries;
    QString m_previewErrorKey;
    QString m_typedSelection;
};
