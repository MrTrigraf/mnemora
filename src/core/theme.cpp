#include "theme.h"
#include "fileio.h"
#include "paths.h"
#include "pathwatch.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {

constexpr int ThemeSchemaVersion = 1;
constexpr double MidLuminance = 0.179;

struct ThemeData {
    QHash<QString, QColor> palette;
    QHash<QString, QColor> syntax;
    QHash<QString, QColor> git;
    QString name;
    QString mode;
    bool hasName = false;
    bool hasMode = false;
    bool hasData = false;
};

const QSet<QString> &paletteKeys()
{
    static const QSet<QString> keys{
        QStringLiteral("background"), QStringLiteral("surface"), QStringLiteral("surface_alt"),
        QStringLiteral("border"), QStringLiteral("foreground"), QStringLiteral("bright_foreground"),
        QStringLiteral("muted"), QStringLiteral("accent"), QStringLiteral("selection"),
        QStringLiteral("selection_foreground"), QStringLiteral("red"), QStringLiteral("yellow"),
        QStringLiteral("orange"), QStringLiteral("green"), QStringLiteral("cyan"),
        QStringLiteral("blue"), QStringLiteral("magenta")
    };
    return keys;
}

const QSet<QString> &syntaxKeys()
{
    static const QSet<QString> keys{
        QStringLiteral("keyword"), QStringLiteral("string"), QStringLiteral("comment"),
        QStringLiteral("number"), QStringLiteral("function"), QStringLiteral("type"),
        QStringLiteral("operator"), QStringLiteral("heading"), QStringLiteral("link"),
        QStringLiteral("code"), QStringLiteral("quote"), QStringLiteral("tag"),
        QStringLiteral("markup"), QStringLiteral("invalid")
    };
    return keys;
}

const QSet<QString> &gitKeys()
{
    static const QSet<QString> keys{
        QStringLiteral("added"), QStringLiteral("modified"), QStringLiteral("deleted"),
        QStringLiteral("conflict"), QStringLiteral("untracked")
    };
    return keys;
}

bool parseHexColor(const QJsonValue &value, QColor *out)
{
    if (!value.isString())
        return false;
    const QString text = value.toString();
    if (text.size() != 7 || text.at(0) != QLatin1Char('#'))
        return false;
    for (int i = 1; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
                         || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))
                         || (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
        if (!hex)
            return false;
    }
    const QColor color(text);
    if (!color.isValid())
        return false;
    if (out)
        *out = color;
    return true;
}

bool readColorMap(const QJsonValue &value, const QSet<QString> &allowed,
                  const QString &section, QHash<QString, QColor> *out, QString *error)
{
    if (!value.isObject()) {
        *error = QStringLiteral("Theme section \"%1\" must be an object.").arg(section);
        return false;
    }
    const QJsonObject object = value.toObject();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            *error = QStringLiteral("Unknown %1 key: %2.").arg(section, it.key());
            return false;
        }
        QColor color;
        if (!parseHexColor(it.value(), &color)) {
            *error = QStringLiteral("Invalid color for %1.%2: expected #RRGGBB.").arg(section, it.key());
            return false;
        }
        out->insert(it.key(), color);
    }
    return true;
}

bool readThemeJson(const QString &path, ThemeData *data, QString *error)
{
    const FileIO::ReadResult read = FileIO::readFile(path, 1024 * 1024);
    if (read.status != FileIO::ReadStatus::Ok) {
        *error = QStringLiteral("Cannot read theme file: %1.").arg(read.error);
        return false;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(read.bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = QStringLiteral("Invalid theme JSON: %1.").arg(parseError.errorString());
        return false;
    }
    if (!document.isObject()) {
        *error = QStringLiteral("Theme root must be a JSON object.");
        return false;
    }

    const QJsonObject root = document.object();
    static const QSet<QString> rootKeys{
        QStringLiteral("version"), QStringLiteral("name"), QStringLiteral("mode"),
        QStringLiteral("palette"), QStringLiteral("syntax"), QStringLiteral("git")
    };
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (!rootKeys.contains(it.key())) {
            *error = QStringLiteral("Unknown theme key: %1.").arg(it.key());
            return false;
        }
    }

    if (!root.contains(QStringLiteral("version"))) {
        *error = QStringLiteral("Theme schema version is missing.");
        return false;
    }
    const QJsonValue versionValue = root.value(QStringLiteral("version"));
    if (!versionValue.isDouble()) {
        *error = QStringLiteral("Theme schema version must be an integer.");
        return false;
    }
    const double versionNumber = versionValue.toDouble();
    if (versionNumber != static_cast<double>(ThemeSchemaVersion)) {
        *error = QStringLiteral("Unsupported theme schema version: %1.").arg(versionNumber);
        return false;
    }

    if (root.contains(QStringLiteral("name"))) {
        const QJsonValue nameValue = root.value(QStringLiteral("name"));
        if (!nameValue.isString() || nameValue.toString().trimmed().isEmpty()) {
            *error = QStringLiteral("Theme \"name\" must be a non-empty string.");
            return false;
        }
        data->name = nameValue.toString().trimmed();
        data->hasName = true;
    }

    if (root.contains(QStringLiteral("mode"))) {
        const QJsonValue modeValue = root.value(QStringLiteral("mode"));
        if (!modeValue.isString()
            || (modeValue.toString() != QStringLiteral("dark")
                && modeValue.toString() != QStringLiteral("light"))) {
            *error = QStringLiteral("Theme \"mode\" must be \"dark\" or \"light\".");
            return false;
        }
        data->mode = modeValue.toString();
        data->hasMode = true;
    }

    bool hasData = false;
    if (root.contains(QStringLiteral("palette"))) {
        if (!readColorMap(root.value(QStringLiteral("palette")), paletteKeys(),
                          QStringLiteral("palette"), &data->palette, error))
            return false;
        hasData = true;
    }
    if (root.contains(QStringLiteral("syntax"))) {
        if (!readColorMap(root.value(QStringLiteral("syntax")), syntaxKeys(),
                          QStringLiteral("syntax"), &data->syntax, error))
            return false;
        hasData = true;
    }
    if (root.contains(QStringLiteral("git"))) {
        if (!readColorMap(root.value(QStringLiteral("git")), gitKeys(),
                          QStringLiteral("git"), &data->git, error))
            return false;
        hasData = true;
    }

    if (!hasData) {
        *error = QStringLiteral("Theme contains no palette, syntax or git data.");
        return false;
    }
    data->hasData = true;
    return true;
}

double srgbToLinear(double value)
{
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

double luminance(const QColor &color)
{
    return 0.2126 * srgbToLinear(color.redF())
           + 0.7152 * srgbToLinear(color.greenF())
           + 0.0722 * srgbToLinear(color.blueF());
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() * (1.0 - t) + b.redF() * t,
                            a.greenF() * (1.0 - t) + b.greenF() * t,
                            a.blueF() * (1.0 - t) + b.blueF() * t);
}

ThemeData hardcodedDefaults()
{
    ThemeData data;
    data.name = QStringLiteral("mnemora-default");
    data.mode = QStringLiteral("dark");
    data.hasName = true;
    data.hasMode = true;
    data.hasData = true;
    data.palette = {
        {QStringLiteral("background"), QColor(QStringLiteral("#16161A"))},
        {QStringLiteral("surface"), QColor(QStringLiteral("#111114"))},
        {QStringLiteral("surface_alt"), QColor(QStringLiteral("#232329"))},
        {QStringLiteral("border"), QColor(QStringLiteral("#2A2A31"))},
        {QStringLiteral("foreground"), QColor(QStringLiteral("#C8C8D0"))},
        {QStringLiteral("bright_foreground"), QColor(QStringLiteral("#ECECF1"))},
        {QStringLiteral("muted"), QColor(QStringLiteral("#8E8E9A"))},
        {QStringLiteral("accent"), QColor(QStringLiteral("#FFD60A"))},
        {QStringLiteral("selection"), QColor(QStringLiteral("#343441"))},
        {QStringLiteral("selection_foreground"), QColor(QStringLiteral("#F5F5F8"))},
        {QStringLiteral("red"), QColor(QStringLiteral("#F7768E"))},
        {QStringLiteral("yellow"), QColor(QStringLiteral("#E0AF68"))},
        {QStringLiteral("orange"), QColor(QStringLiteral("#FF9E64"))},
        {QStringLiteral("green"), QColor(QStringLiteral("#9ECE6A"))},
        {QStringLiteral("cyan"), QColor(QStringLiteral("#7DCFFF"))},
        {QStringLiteral("blue"), QColor(QStringLiteral("#7AA2F7"))},
        {QStringLiteral("magenta"), QColor(QStringLiteral("#BB9AF7"))}
    };
    return data;
}

void deriveExternalRoles(QHash<QString, QColor> *palette, const QSet<QString> &provided)
{
    const QColor background = palette->value(QStringLiteral("background"));
    const QColor foreground = palette->value(QStringLiteral("foreground"));
    const QColor accent = palette->value(QStringLiteral("accent"));
    const bool lightSurface = luminance(background) > 0.45;
    const QColor extreme = lightSurface ? QColor(Qt::black) : QColor(Qt::white);

    if (!provided.contains(QStringLiteral("surface")))
        palette->insert(QStringLiteral("surface"), mix(background, foreground, 0.05));
    if (!provided.contains(QStringLiteral("surface_alt")))
        palette->insert(QStringLiteral("surface_alt"), mix(background, foreground, 0.09));
    if (!provided.contains(QStringLiteral("border")))
        palette->insert(QStringLiteral("border"), mix(background, foreground, 0.16));
    if (!provided.contains(QStringLiteral("bright_foreground")))
        palette->insert(QStringLiteral("bright_foreground"), mix(foreground, extreme, 0.22));
    if (!provided.contains(QStringLiteral("muted")))
        palette->insert(QStringLiteral("muted"), mix(foreground, background, 0.42));
    if (!provided.contains(QStringLiteral("selection")))
        palette->insert(QStringLiteral("selection"), mix(background, accent, 0.28));
    if (!provided.contains(QStringLiteral("selection_foreground")))
        palette->insert(QStringLiteral("selection_foreground"),
                        palette->value(QStringLiteral("bright_foreground")));
}

QHash<QString, QColor> deriveSyntaxRoles(const QHash<QString, QColor> &palette)
{
    return {
        {QStringLiteral("keyword"), palette.value(QStringLiteral("magenta"))},
        {QStringLiteral("string"), palette.value(QStringLiteral("green"))},
        {QStringLiteral("comment"), palette.value(QStringLiteral("muted"))},
        {QStringLiteral("number"), palette.value(QStringLiteral("orange"))},
        {QStringLiteral("function"), palette.value(QStringLiteral("blue"))},
        {QStringLiteral("type"), palette.value(QStringLiteral("cyan"))},
        {QStringLiteral("operator"), palette.value(QStringLiteral("foreground"))},
        {QStringLiteral("heading"), palette.value(QStringLiteral("accent"))},
        {QStringLiteral("link"), palette.value(QStringLiteral("blue"))},
        {QStringLiteral("code"), palette.value(QStringLiteral("green"))},
        {QStringLiteral("quote"), palette.value(QStringLiteral("cyan"))},
        {QStringLiteral("tag"), palette.value(QStringLiteral("red"))},
        {QStringLiteral("markup"), palette.value(QStringLiteral("muted"))},
        {QStringLiteral("invalid"), palette.value(QStringLiteral("red"))}
    };
}

QHash<QString, QColor> deriveGitRoles(const QHash<QString, QColor> &palette)
{
    return {
        {QStringLiteral("added"), palette.value(QStringLiteral("green"))},
        {QStringLiteral("modified"), palette.value(QStringLiteral("yellow"))},
        {QStringLiteral("deleted"), palette.value(QStringLiteral("red"))},
        {QStringLiteral("conflict"), palette.value(QStringLiteral("magenta"))},
        {QStringLiteral("untracked"), palette.value(QStringLiteral("cyan"))}
    };
}

} // namespace

Theme::Theme(const QString &themePath, QObject *parent)
    : QObject(parent),
      m_themePath(themePath.isEmpty() ? AppPaths::themeFile() : themePath)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);
    reload();
}

void Theme::setTextScale(qreal scale)
{
    if (scale < 0.7)
        scale = 0.7;
    if (scale > 2.0)
        scale = 2.0;
    scale = qRound(scale * 100.0) / 100.0;
    if (qAbs(m_textScale - scale) < 0.001)
        return;
    m_textScale = scale;
    emit changed();
}

QColor Theme::role(const QString &key) const
{
    return m_roles.value(key, QColor(QStringLiteral("#888888")));
}

QColor Theme::secondaryForeground() const
{
    const QColor fg = foreground(), bg = background();
    const double keep = 0.68;
    return QColor::fromRgbF(fg.redF() * keep + bg.redF() * (1.0 - keep),
                            fg.greenF() * keep + bg.greenF() * (1.0 - keep),
                            fg.blueF() * keep + bg.blueF() * (1.0 - keep));
}

QColor Theme::tint(const QColor &color, qreal alpha) const
{
    return QColor::fromRgbF(color.redF(), color.greenF(), color.blueF(), alpha);
}

QVariantMap Theme::syntaxColors() const
{
    static const QStringList keys{
        QStringLiteral("keyword"), QStringLiteral("string"), QStringLiteral("comment"),
        QStringLiteral("number"), QStringLiteral("function"), QStringLiteral("type"),
        QStringLiteral("operator"), QStringLiteral("heading"), QStringLiteral("link"),
        QStringLiteral("code"), QStringLiteral("quote"), QStringLiteral("tag"),
        QStringLiteral("markup"), QStringLiteral("invalid")
    };
    QVariantMap colors;
    for (const QString &key : keys)
        colors.insert(key, m_roles.value(QStringLiteral("syntax.") + key));
    return colors;
}

QVariantMap Theme::paletteColors() const
{
    static const QStringList keys{
        QStringLiteral("background"), QStringLiteral("surface"), QStringLiteral("surface_alt"),
        QStringLiteral("border"), QStringLiteral("foreground"), QStringLiteral("bright_foreground"),
        QStringLiteral("muted"), QStringLiteral("accent"), QStringLiteral("accent_foreground"),
        QStringLiteral("selection"), QStringLiteral("selection_foreground"),
        QStringLiteral("red"), QStringLiteral("yellow"), QStringLiteral("orange"),
        QStringLiteral("green"), QStringLiteral("cyan"), QStringLiteral("blue"),
        QStringLiteral("magenta")
    };
    QVariantMap colors;
    for (const QString &key : keys)
        colors.insert(key, m_roles.value(key));
    return colors;
}

void Theme::rearmWatch()
{
    QStringList wanted;

    const auto addExisting = [&wanted](const QString &path) {
        if (path.isEmpty())
            return;
        const QFileInfo info(path);
        if (info.exists())
            wanted.append(QDir::cleanPath(info.absoluteFilePath()));
    };

    const QFileInfo themeInfo(m_themePath);
    addExisting(m_themePath);
    addExisting(themeInfo.absolutePath());

    const QString canonical = themeInfo.canonicalFilePath();
    if (!canonical.isEmpty()) {
        addExisting(canonical);
        addExisting(QFileInfo(canonical).absolutePath());
    }

    const QString ancestor = nearestExistingAncestor(m_themePath);
    if (!ancestor.isEmpty()) {
        addExisting(ancestor);
        addExisting(QFileInfo(ancestor).absolutePath());
    }

    const QString parentAncestor = nearestExistingAncestor(themeInfo.absolutePath());
    if (!parentAncestor.isEmpty()) {
        addExisting(parentAncestor);
        addExisting(QFileInfo(parentAncestor).absolutePath());
    }

    wanted.removeDuplicates();
    wanted.removeAll(QStringLiteral("/"));

    const QStringList watched = m_watcher.files() + m_watcher.directories();
    QStringList toRemove;
    for (const QString &path : watched) {
        if (!wanted.contains(path))
            toRemove.append(path);
    }
    if (!toRemove.isEmpty())
        m_watcher.removePaths(toRemove);

    const QStringList armed = m_watcher.files() + m_watcher.directories();
    for (const QString &path : wanted) {
        if (!armed.contains(path) && QFileInfo::exists(path))
            m_watcher.addPath(path);
    }
}

void Theme::reload()
{
    ThemeData defaults;
    QString defaultsError;
    if (!readThemeJson(QStringLiteral(":/themes/default.json"), &defaults, &defaultsError))
        defaults = hardcodedDefaults();

    ThemeData external;
    bool externalPresent = false;
    bool externalValid = false;
    QString warning;

    const QFileInfo themeInfo(m_themePath);
    if (themeInfo.isSymLink() && !themeInfo.exists()) {
        warning = QStringLiteral("Theme symlink is broken; built-in theme is used.");
    } else if (themeInfo.exists()) {
        externalPresent = true;
        if (!themeInfo.isFile()) {
            warning = QStringLiteral("Theme path is not a regular file; built-in theme is used.");
        } else {
            QString externalError;
            if (readThemeJson(m_themePath, &external, &externalError)) {
                externalValid = true;
            } else {
                warning = externalError + QStringLiteral(" Built-in theme is used.");
            }
        }
    }
    Q_UNUSED(externalPresent);

    QHash<QString, QColor> palette = defaults.palette;
    QHash<QString, QColor> syntax;
    QHash<QString, QColor> git;
    QString source;
    QString name;
    bool light = defaults.mode == QStringLiteral("light");

    if (externalValid) {
        QSet<QString> provided;
        for (auto it = external.palette.constBegin(); it != external.palette.constEnd(); ++it) {
            palette.insert(it.key(), it.value());
            provided.insert(it.key());
        }
        deriveExternalRoles(&palette, provided);

        if (external.hasMode)
            light = external.mode == QStringLiteral("light");
        else
            light = luminance(palette.value(QStringLiteral("background"))) > 0.45;

        syntax = deriveSyntaxRoles(palette);
        for (auto it = external.syntax.constBegin(); it != external.syntax.constEnd(); ++it)
            syntax.insert(it.key(), it.value());
        git = deriveGitRoles(palette);
        for (auto it = external.git.constBegin(); it != external.git.constEnd(); ++it)
            git.insert(it.key(), it.value());

        source = themeInfo.canonicalFilePath().isEmpty() ? themeInfo.absoluteFilePath()
                                                         : themeInfo.canonicalFilePath();
        name = external.hasName ? external.name : QStringLiteral("external-theme");

        m_name = name;
        m_source = source;
        m_warning.clear();
        m_usingFallback = false;
        m_light = light;
    } else {
        if (defaults.hasMode)
            light = defaults.mode == QStringLiteral("light");
        else
            light = luminance(palette.value(QStringLiteral("background"))) > 0.45;

        syntax = deriveSyntaxRoles(palette);
        for (auto it = defaults.syntax.constBegin(); it != defaults.syntax.constEnd(); ++it)
            syntax.insert(it.key(), it.value());
        git = deriveGitRoles(palette);
        for (auto it = defaults.git.constBegin(); it != defaults.git.constEnd(); ++it)
            git.insert(it.key(), it.value());

        m_name = defaults.hasName ? defaults.name : QStringLiteral("mnemora-default");
        m_source = QStringLiteral(":/themes/default.json");
        m_warning = warning;
        m_usingFallback = true;
        m_light = light;
    }

    m_roles.clear();
    static const QStringList paletteRoleKeys{
        QStringLiteral("background"), QStringLiteral("surface"), QStringLiteral("surface_alt"),
        QStringLiteral("border"), QStringLiteral("foreground"), QStringLiteral("bright_foreground"),
        QStringLiteral("muted"), QStringLiteral("accent"), QStringLiteral("selection"),
        QStringLiteral("selection_foreground"), QStringLiteral("red"), QStringLiteral("yellow"),
        QStringLiteral("orange"), QStringLiteral("green"), QStringLiteral("cyan"),
        QStringLiteral("blue"), QStringLiteral("magenta")
    };
    for (const QString &key : paletteRoleKeys)
        m_roles.insert(key, palette.value(key));

    const QColor accent = palette.value(QStringLiteral("accent"));
    m_roles.insert(QStringLiteral("accent_foreground"),
                   luminance(accent) > MidLuminance ? QColor(Qt::black) : QColor(Qt::white));

    for (auto it = syntax.constBegin(); it != syntax.constEnd(); ++it)
        m_roles.insert(QStringLiteral("syntax.") + it.key(), it.value());
    for (auto it = git.constBegin(); it != git.constEnd(); ++it)
        m_roles.insert(QStringLiteral("git.") + it.key(), it.value());

    rearmWatch();
    emit changed();
}
