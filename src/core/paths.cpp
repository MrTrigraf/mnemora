#include "paths.h"

#include <QDir>
#include <QStandardPaths>

namespace AppPaths {

QString configDir()
{
    const QString overrideDir = qEnvironmentVariable("MNEMORA_CONFIG_DIR").trimmed();
    if (!overrideDir.isEmpty())
        return QDir::cleanPath(overrideDir);

    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.config");
    return QDir::cleanPath(base + QStringLiteral("/mnemora"));
}

QString themeFile()
{
    return configDir() + QStringLiteral("/theme.json");
}

QString settingsFile()
{
    return configDir() + QStringLiteral("/settings.json");
}

} // namespace AppPaths
