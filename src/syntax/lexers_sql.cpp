#include "lexer.h"

#include <QSet>
#include <QString>

namespace {

const QSet<QString> &sqlKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("ADD"), QStringLiteral("ALL"), QStringLiteral("ALTER"),
        QStringLiteral("AND"), QStringLiteral("ANY"), QStringLiteral("AS"),
        QStringLiteral("ASC"), QStringLiteral("BEGIN"), QStringLiteral("BETWEEN"),
        QStringLiteral("BY"), QStringLiteral("CASCADE"), QStringLiteral("CASE"),
        QStringLiteral("CHECK"), QStringLiteral("COLUMN"), QStringLiteral("COMMIT"),
        QStringLiteral("CONSTRAINT"), QStringLiteral("CREATE"), QStringLiteral("CROSS"),
        QStringLiteral("DATABASE"), QStringLiteral("DEFAULT"), QStringLiteral("DELETE"),
        QStringLiteral("DESC"), QStringLiteral("DISTINCT"), QStringLiteral("DROP"),
        QStringLiteral("ELSE"), QStringLiteral("END"), QStringLiteral("EXISTS"),
        QStringLiteral("FOREIGN"), QStringLiteral("FROM"), QStringLiteral("FULL"),
        QStringLiteral("GROUP"), QStringLiteral("HAVING"), QStringLiteral("IF"),
        QStringLiteral("IN"), QStringLiteral("INDEX"), QStringLiteral("INNER"),
        QStringLiteral("INSERT"), QStringLiteral("INTO"), QStringLiteral("IS"),
        QStringLiteral("JOIN"), QStringLiteral("KEY"), QStringLiteral("LEFT"),
        QStringLiteral("LIKE"), QStringLiteral("LIMIT"), QStringLiteral("NOT"),
        QStringLiteral("NULL"), QStringLiteral("OFFSET"), QStringLiteral("ON"),
        QStringLiteral("OR"), QStringLiteral("ORDER"), QStringLiteral("OUTER"),
        QStringLiteral("PRIMARY"), QStringLiteral("REFERENCES"), QStringLiteral("RETURNING"),
        QStringLiteral("RIGHT"), QStringLiteral("ROLLBACK"), QStringLiteral("ROW"),
        QStringLiteral("SELECT"), QStringLiteral("SET"), QStringLiteral("TABLE"),
        QStringLiteral("THEN"), QStringLiteral("TRANSACTION"), QStringLiteral("TRIGGER"),
        QStringLiteral("UNION"), QStringLiteral("UNIQUE"), QStringLiteral("UPDATE"),
        QStringLiteral("USING"), QStringLiteral("VALUES"), QStringLiteral("VIEW"),
        QStringLiteral("WHEN"), QStringLiteral("WHERE"), QStringLiteral("WITH")
    };
    return words;
}

const QSet<QString> &sqlTypes()
{
    static const QSet<QString> words{
        QStringLiteral("BIGINT"), QStringLiteral("BINARY"), QStringLiteral("BIT"),
        QStringLiteral("BLOB"), QStringLiteral("BOOL"), QStringLiteral("BOOLEAN"),
        QStringLiteral("CHAR"), QStringLiteral("CHARACTER"), QStringLiteral("DATE"),
        QStringLiteral("DATETIME"), QStringLiteral("DECIMAL"), QStringLiteral("DOUBLE"),
        QStringLiteral("FLOAT"), QStringLiteral("INT"), QStringLiteral("INTEGER"),
        QStringLiteral("JSON"), QStringLiteral("JSONB"), QStringLiteral("NUMERIC"),
        QStringLiteral("REAL"), QStringLiteral("SERIAL"), QStringLiteral("SMALLINT"),
        QStringLiteral("TEXT"), QStringLiteral("TIME"), QStringLiteral("TIMESTAMP"),
        QStringLiteral("TINYINT"), QStringLiteral("UUID"), QStringLiteral("VARBINARY"),
        QStringLiteral("VARCHAR")
    };
    return words;
}

bool isSpace(QChar c)
{
    return c.isSpace();
}

int scanSqlQuoted(const QString &line, int start, QChar quote, QChar escapeQuote, bool *closed)
{
    const int n = line.size();
    int i = start + 1;
    while (i < n) {
        const QChar c = line.at(i);
        if (c == escapeQuote && i + 1 < n && line.at(i + 1) == escapeQuote) {
            i += 2;
            continue;
        }
        if (c == QLatin1Char('\\') && quote == QLatin1Char('\'') && i + 1 < n) {
            i += 2;
            continue;
        }
        if (c == quote) {
            if (closed)
                *closed = true;
            return i + 1;
        }
        ++i;
    }
    if (closed)
        *closed = false;
    return n;
}

bool isSqlOperatorChar(QChar c)
{
    static const QString chars = QStringLiteral("+-*/%=<>!&|^~?:;,.()[]{}@#");
    return chars.contains(c);
}

} // namespace

namespace LexerDetail {

LexerState lexSql(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1) {
        const int end = line.indexOf(QStringLiteral("*/"));
        if (end < 0) {
            appendToken(tokens, 0, n, TokenKind::Comment);
            return state;
        }
        appendToken(tokens, 0, end + 2, TokenKind::Comment);
        state = LexerState{};
        i = end + 2;
    } else if (state.mode == 2 || state.mode == 3 || state.mode == 4) {
        const QChar quote = state.mode == 2 ? QLatin1Char('\'')
                          : state.mode == 3 ? QLatin1Char('"') : QLatin1Char('`');
        bool closed = false;
        const int end = scanSqlQuoted(line, -1, quote, quote, &closed);
        const TokenKind kind = state.mode == 2 ? TokenKind::String : TokenKind::Type;
        appendToken(tokens, 0, end, kind);
        if (!closed)
            return state;
        state = LexerState{};
        i = end;
    }

    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('-') && i + 1 < n && line.at(i + 1) == QLatin1Char('-')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('/') && i + 1 < n && line.at(i + 1) == QLatin1Char('*')) {
            const int end = line.indexOf(QStringLiteral("*/"), i + 2);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Comment);
                state.mode = 1;
                return state;
            }
            appendToken(tokens, i, end + 2 - i, TokenKind::Comment);
            i = end + 2;
            continue;
        }
        if (c == QLatin1Char('\'') || c == QLatin1Char('"') || c == QLatin1Char('`')) {
            bool closed = false;
            const int end = scanSqlQuoted(line, i, c, c, &closed);
            appendToken(tokens, i, end - i,
                        c == QLatin1Char('\'') ? TokenKind::String : TokenKind::Type);
            if (!closed) {
                state.mode = c == QLatin1Char('\'') ? 2 : (c == QLatin1Char('"') ? 3 : 4);
                return state;
            }
            i = end;
            continue;
        }
        if (c.isDigit()) {
            int j = i + 1;
            while (j < n && (line.at(j).isDigit() || line.at(j) == QLatin1Char('.')
                             || line.at(j) == QLatin1Char('_')))
                ++j;
            if (j < n && (line.at(j) == QLatin1Char('e') || line.at(j) == QLatin1Char('E'))) {
                ++j;
                if (j < n && (line.at(j) == QLatin1Char('+') || line.at(j) == QLatin1Char('-')))
                    ++j;
                while (j < n && line.at(j).isDigit())
                    ++j;
            }
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            const QString upper = word.toUpper();
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (sqlKeywords().contains(upper))
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            else if (sqlTypes().contains(upper))
                appendToken(tokens, i, j - i, TokenKind::Type);
            else if (next < n && line.at(next) == QLatin1Char('('))
                appendToken(tokens, i, j - i, TokenKind::Function);
            i = j;
            continue;
        }
        if (isSqlOperatorChar(c)) {
            int j = i + 1;
            while (j < n && isSqlOperatorChar(line.at(j)))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Operator);
            i = j;
            continue;
        }
        ++i;
    }
    return state;
}

} // namespace LexerDetail
