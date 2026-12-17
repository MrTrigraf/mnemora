#include "language.h"

#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace {

struct LanguageInfo {
    LanguageId id;
    const char *name;
    const char *displayName;
    QStringList extensions;
};

const QVector<LanguageInfo> &languageInfos()
{
    static const QVector<LanguageInfo> infos{
        {LanguageId::Plain, "plain", "Plain Text", {}},
        {LanguageId::Cpp, "cpp", "C++",
         {QStringLiteral("c"), QStringLiteral("cc"), QStringLiteral("cpp"), QStringLiteral("cxx"),
          QStringLiteral("c++"), QStringLiteral("h"), QStringLiteral("hh"), QStringLiteral("hpp"),
          QStringLiteral("hxx"), QStringLiteral("h++"), QStringLiteral("inl"), QStringLiteral("ipp"),
          QStringLiteral("tpp")}},
        {LanguageId::Rust, "rust", "Rust", {QStringLiteral("rs")}},
        {LanguageId::Go, "go", "Go", {QStringLiteral("go")}},
        {LanguageId::Python, "python", "Python",
         {QStringLiteral("py"), QStringLiteral("pyw"), QStringLiteral("pyi")}},
        {LanguageId::JavaScript, "javascript", "JavaScript",
         {QStringLiteral("js"), QStringLiteral("jsx"), QStringLiteral("ts"), QStringLiteral("tsx"),
          QStringLiteral("mjs"), QStringLiteral("cjs"), QStringLiteral("mts"), QStringLiteral("cts")}},
        {LanguageId::Java, "java", "Java", {QStringLiteral("java")}},
        {LanguageId::CSharp, "csharp", "C#",
         {QStringLiteral("cs"), QStringLiteral("csx")}},
        {LanguageId::Php, "php", "PHP",
         {QStringLiteral("php"), QStringLiteral("phtml"), QStringLiteral("php3"),
          QStringLiteral("php4"), QStringLiteral("php5"), QStringLiteral("phps")}},
        {LanguageId::Ruby, "ruby", "Ruby",
         {QStringLiteral("rb"), QStringLiteral("rake"), QStringLiteral("gemspec")}},
        {LanguageId::Shell, "shell", "Shell",
         {QStringLiteral("sh"), QStringLiteral("bash"), QStringLiteral("zsh"),
          QStringLiteral("ksh"), QStringLiteral("fish")}},
        {LanguageId::Lua, "lua", "Lua", {QStringLiteral("lua")}},
        {LanguageId::Json, "json", "JSON",
         {QStringLiteral("json"), QStringLiteral("jsonc")}},
        {LanguageId::Yaml, "yaml", "YAML",
         {QStringLiteral("yaml"), QStringLiteral("yml")}},
        {LanguageId::Toml, "toml", "TOML", {QStringLiteral("toml")}},
        {LanguageId::Ini, "ini", "INI",
         {QStringLiteral("ini"), QStringLiteral("cfg"), QStringLiteral("conf"),
          QStringLiteral("properties")}},
        {LanguageId::Xml, "xml", "XML",
         {QStringLiteral("xml"), QStringLiteral("xsd"), QStringLiteral("xsl"),
          QStringLiteral("xslt"), QStringLiteral("svg"), QStringLiteral("plist")}},
        {LanguageId::Html, "html", "HTML",
         {QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("xhtml")}},
        {LanguageId::Css, "css", "CSS",
         {QStringLiteral("css"), QStringLiteral("scss"), QStringLiteral("sass"),
          QStringLiteral("less")}},
        {LanguageId::Sql, "sql", "SQL", {QStringLiteral("sql")}},
        {LanguageId::Markdown, "markdown", "Markdown",
         {QStringLiteral("md"), QStringLiteral("markdown"), QStringLiteral("mdown"),
          QStringLiteral("mkd")}}
    };
    return infos;
}

LanguageId idForExactName(const QString &fileName)
{
    static const QHash<QString, LanguageId> exact{
        {QStringLiteral("Rakefile"), LanguageId::Ruby},
        {QStringLiteral("Gemfile"), LanguageId::Ruby},
        {QStringLiteral(".bashrc"), LanguageId::Shell},
        {QStringLiteral(".zshrc"), LanguageId::Shell},
        {QStringLiteral(".profile"), LanguageId::Shell},
        {QStringLiteral(".bash_profile"), LanguageId::Shell},
        {QStringLiteral(".editorconfig"), LanguageId::Ini},
        {QStringLiteral(".gitconfig"), LanguageId::Ini}
    };
    return exact.value(fileName, LanguageId::Plain);
}

} // namespace

QString LanguageRegistry::name(LanguageId id)
{
    for (const LanguageInfo &info : languageInfos()) {
        if (info.id == id)
            return QString::fromLatin1(info.name);
    }
    return QStringLiteral("plain");
}

QString LanguageRegistry::displayName(LanguageId id)
{
    for (const LanguageInfo &info : languageInfos()) {
        if (info.id == id)
            return QString::fromLatin1(info.displayName);
    }
    return QStringLiteral("Plain Text");
}

LanguageId LanguageRegistry::fromName(const QString &name)
{
    const QString lower = name.trimmed().toLower();
    for (const LanguageInfo &info : languageInfos()) {
        if (lower == QString::fromLatin1(info.name))
            return info.id;
    }
    return LanguageId::Plain;
}

QStringList LanguageRegistry::extensions(LanguageId id)
{
    for (const LanguageInfo &info : languageInfos()) {
        if (info.id == id)
            return info.extensions;
    }
    return {};
}

QVector<LanguageId> LanguageRegistry::all()
{
    QVector<LanguageId> ids;
    const QVector<LanguageInfo> &infos = languageInfos();
    ids.reserve(infos.size());
    for (const LanguageInfo &info : infos)
        ids.append(info.id);
    return ids;
}

LanguageId LanguageRegistry::detectByExtension(const QString &extension)
{
    const QString ext = extension.trimmed().toLower();
    if (ext.isEmpty())
        return LanguageId::Plain;
    for (const LanguageInfo &info : languageInfos()) {
        if (info.extensions.contains(ext))
            return info.id;
    }
    return LanguageId::Plain;
}

LanguageId LanguageRegistry::detectByFileName(const QString &fileName)
{
    const QString base = QFileInfo(fileName).fileName();
    const LanguageId exact = idForExactName(base);
    if (exact != LanguageId::Plain)
        return exact;
    const int dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot >= 0 && dot + 1 < base.size())
        return detectByExtension(base.mid(dot + 1));
    return LanguageId::Plain;
}

LanguageId LanguageRegistry::detectByShebang(const QString &firstLine)
{
    const QString line = firstLine.trimmed();
    if (!line.startsWith(QStringLiteral("#!")))
        return LanguageId::Plain;

    const QString body = line.mid(2).trimmed();
    const QStringList tokens = body.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (tokens.isEmpty())
        return LanguageId::Plain;

    for (int i = 0; i < tokens.size(); ++i) {
        const QString token = tokens.at(i).toLower();
        const QString base = token.section(QLatin1Char('/'), -1);
        if (base == QStringLiteral("env")) {
            // Skip env options and the variable assignment.
            while (i + 1 < tokens.size() && tokens.at(i + 1).startsWith(QLatin1Char('-')))
                ++i;
            continue;
        }
        if (base == QStringLiteral("python") || base.startsWith(QStringLiteral("python")))
            return LanguageId::Python;
        if (base == QStringLiteral("ruby") || base.startsWith(QStringLiteral("ruby")))
            return LanguageId::Ruby;
        if (base == QStringLiteral("node") || base == QStringLiteral("nodejs")
            || base == QStringLiteral("deno") || base == QStringLiteral("bun")
            || base == QStringLiteral("ts-node"))
            return LanguageId::JavaScript;
        if (base == QStringLiteral("sh") || base == QStringLiteral("bash")
            || base == QStringLiteral("zsh") || base == QStringLiteral("ksh")
            || base == QStringLiteral("dash") || base == QStringLiteral("fish"))
            return LanguageId::Shell;
        if (base == QStringLiteral("lua") || base.startsWith(QStringLiteral("lua")))
            return LanguageId::Lua;
        if (base == QStringLiteral("php") || base.startsWith(QStringLiteral("php")))
            return LanguageId::Php;
        if (base == QStringLiteral("perl"))
            return LanguageId::Plain;
    }
    return LanguageId::Plain;
}

LanguageId LanguageRegistry::detect(const QString &filePath, const QString &firstLine)
{
    const QString base = QFileInfo(filePath).fileName();
    const LanguageId exact = idForExactName(base);
    if (exact != LanguageId::Plain)
        return exact;

    const int dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot >= 0 && dot + 1 < base.size()) {
        const LanguageId byExtension = detectByExtension(base.mid(dot + 1));
        if (byExtension != LanguageId::Plain)
            return byExtension;
    }

    const LanguageId byShebang = detectByShebang(firstLine);
    if (byShebang != LanguageId::Plain)
        return byShebang;
    return LanguageId::Plain;
}
