#include "translator.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>

Translator::Translator(const QString &localeName, QObject *parent)
    : QObject(parent)
{
    const QString requested = localeName.isEmpty() ? QLocale::system().name() : localeName;
    m_language = requested.startsWith(QStringLiteral("ru"), Qt::CaseInsensitive)
                     ? QStringLiteral("ru")
                     : QStringLiteral("en");

    m_strings = readCatalog(QStringLiteral(":/i18n/en.json"));
    if (m_language == QStringLiteral("ru")) {
        const auto ru = readCatalog(QStringLiteral(":/i18n/ru.json"));
        for (auto it = ru.constBegin(); it != ru.constEnd(); ++it)
            m_strings.insert(it.key(), it.value());
    }
}

QHash<QString, QString> Translator::readCatalog(const QString &resourcePath)
{
    QHash<QString, QString> result;
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly))
        return result;

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return result;

    const QJsonObject object = document.object();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (it.value().isString())
            result.insert(it.key(), it.value().toString());
    }
    return result;
}

QString Translator::t(const QString &key) const
{
    return m_strings.value(key, key);
}
