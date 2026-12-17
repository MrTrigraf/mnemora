#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

enum class LanguageId {
    Plain = 0,
    Cpp,
    Rust,
    Go,
    Python,
    JavaScript,
    Java,
    CSharp,
    Php,
    Ruby,
    Shell,
    Lua,
    Json,
    Yaml,
    Toml,
    Ini,
    Xml,
    Html,
    Css,
    Sql,
    Markdown,
    TypeScript,
    Kotlin,
    Swift,
    Dart,
    Scala,
    R,
    PowerShell,
    Dockerfile,
    Makefile,
    Nginx,
    GraphQL,
    Protobuf,
    Terraform,
    Elixir,
    Haskell,
    Zig
};

class LanguageRegistry {
public:
    static QString name(LanguageId id);
    static QString displayName(LanguageId id);
    static LanguageId fromName(const QString &name);
    static QStringList extensions(LanguageId id);
    static QVector<LanguageId> all();

    static LanguageId detect(const QString &filePath, const QString &firstLine = QString());
    static LanguageId detectByFileName(const QString &fileName);
    static LanguageId detectByExtension(const QString &extension);
    static LanguageId detectByShebang(const QString &firstLine);
};
