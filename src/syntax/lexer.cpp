#include "lexer.h"

QString tokenKindName(TokenKind kind)
{
    switch (kind) {
    case TokenKind::Default: return QStringLiteral("default");
    case TokenKind::Keyword: return QStringLiteral("keyword");
    case TokenKind::Type: return QStringLiteral("type");
    case TokenKind::String: return QStringLiteral("string");
    case TokenKind::Comment: return QStringLiteral("comment");
    case TokenKind::Number: return QStringLiteral("number");
    case TokenKind::Function: return QStringLiteral("function");
    case TokenKind::Operator: return QStringLiteral("operator");
    case TokenKind::Heading: return QStringLiteral("heading");
    case TokenKind::Link: return QStringLiteral("link");
    case TokenKind::Code: return QStringLiteral("code");
    case TokenKind::Quote: return QStringLiteral("quote");
    case TokenKind::Tag: return QStringLiteral("tag");
    case TokenKind::Markup: return QStringLiteral("markup");
    case TokenKind::Invalid: return QStringLiteral("invalid");
    }
    return QStringLiteral("default");
}

void appendToken(QVector<Token> *tokens, int start, int length, TokenKind kind)
{
    if (!tokens || length <= 0 || start < 0)
        return;
    if (!tokens->isEmpty()) {
        const Token &last = tokens->last();
        if (start < last.start + last.length)
            return;
    }
    tokens->append(Token{start, length, kind});
}

bool isIdentifierStart(QChar c)
{
    return c.isLetter() || c == QLatin1Char('_');
}

bool isIdentifierPart(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

LexerState lexLine(LanguageId language, const QString &line, const LexerState &inputState,
                   QVector<Token> *tokens)
{
    if (tokens)
        tokens->clear();

    switch (language) {
    case LanguageId::Plain:
        return LexerState{};
    case LanguageId::Cpp:
        return LexerDetail::lexCpp(line, inputState, tokens);
    case LanguageId::Rust:
        return LexerDetail::lexRust(line, inputState, tokens);
    case LanguageId::Go:
        return LexerDetail::lexGo(line, inputState, tokens);
    case LanguageId::JavaScript:
        return LexerDetail::lexJavaScript(line, inputState, tokens);
    case LanguageId::Java:
        return LexerDetail::lexJava(line, inputState, tokens);
    case LanguageId::CSharp:
        return LexerDetail::lexCSharp(line, inputState, tokens);
    case LanguageId::Php:
        return LexerDetail::lexPhp(line, inputState, tokens);
    case LanguageId::Python:
        return LexerDetail::lexPython(line, inputState, tokens);
    case LanguageId::Ruby:
        return LexerDetail::lexRuby(line, inputState, tokens);
    case LanguageId::Shell:
        return LexerDetail::lexShell(line, inputState, tokens);
    case LanguageId::Lua:
        return LexerDetail::lexLua(line, inputState, tokens);
    case LanguageId::Json:
        return LexerDetail::lexJson(line, inputState, tokens);
    case LanguageId::Yaml:
        return LexerDetail::lexYaml(line, inputState, tokens);
    case LanguageId::Toml:
        return LexerDetail::lexToml(line, inputState, tokens);
    case LanguageId::Ini:
        return LexerDetail::lexIni(line, inputState, tokens);
    case LanguageId::Xml:
        return LexerDetail::lexXml(line, inputState, tokens);
    case LanguageId::Html:
        return LexerDetail::lexHtml(line, inputState, tokens);
    case LanguageId::Css:
        return LexerDetail::lexCss(line, inputState, tokens);
    case LanguageId::Sql:
        return LexerDetail::lexSql(line, inputState, tokens);
    case LanguageId::Markdown:
        return LexerDetail::lexMarkdown(line, inputState, tokens);
    }
    return LexerState{};
}
