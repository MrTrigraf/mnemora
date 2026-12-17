#pragma once

#include "language.h"

#include <QString>
#include <QVector>

enum class TokenKind {
    Default = 0,
    Keyword,
    Type,
    String,
    Comment,
    Number,
    Function,
    Operator,
    Heading,
    Link,
    Code,
    Quote,
    Tag,
    Markup,
    Invalid
};

QString tokenKindName(TokenKind kind);

struct Token {
    int start = 0;
    int length = 0;
    TokenKind kind = TokenKind::Default;
};

struct LexerState {
    quint16 mode = 0;
    quint8 aux = 0;
    quint8 flags = 0;

    bool operator==(const LexerState &other) const
    {
        return mode == other.mode && aux == other.aux && flags == other.flags;
    }
    bool operator!=(const LexerState &other) const { return !(*this == other); }
};

void appendToken(QVector<Token> *tokens, int start, int length, TokenKind kind);
bool isIdentifierStart(QChar c);
bool isIdentifierPart(QChar c);

LexerState lexLine(LanguageId language, const QString &line, const LexerState &inputState,
                   QVector<Token> *tokens);

namespace LexerDetail {
LexerState lexCpp(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexRust(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexGo(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexJava(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexCSharp(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexJavaScript(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexPhp(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexPython(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexRuby(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexShell(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexLua(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexJson(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexYaml(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexToml(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexIni(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexXml(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexHtml(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexCss(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexSql(const QString &line, const LexerState &state, QVector<Token> *tokens);
LexerState lexMarkdown(const QString &line, const LexerState &state, QVector<Token> *tokens);
} // namespace LexerDetail
