#pragma once

#include <QHash>
#include <QObject>
#include <QString>

class Translator : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)

public:
    explicit Translator(const QString &localeName = QString(), QObject *parent = nullptr);

    QString language() const { return m_language; }

    Q_INVOKABLE QString t(const QString &key) const;

signals:
    void languageChanged();

private:
    static QHash<QString, QString> readCatalog(const QString &resourcePath);

    QString m_language;
    QHash<QString, QString> m_strings;
};
