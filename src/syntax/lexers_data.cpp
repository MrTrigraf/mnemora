#include "lexer.h"

#include <QSet>
#include <QString>

namespace {

bool isSpace(QChar c)
{
    return c.isSpace();
}

bool isOperatorChar(QChar c)
{
    static const QString chars = QStringLiteral("+-*/%=<>!&|^~?:;,.(){}[]@#\\");
    return chars.contains(c);
}

void appendOperatorRun(const QString &line, int *index, QVector<Token> *tokens)
{
    const int n = line.size();
    int j = *index + 1;
    while (j < n && isOperatorChar(line.at(j)))
        ++j;
    appendToken(tokens, *index, j - *index, TokenKind::Operator);
    *index = j;
}

int scanQuoted(const QString &line, int start, QChar quote, bool doubledEscape, bool *closed)
{
    const int n = line.size();
    int i = start + 1;
    while (i < n) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('\\') && i + 1 < n && !doubledEscape) {
            i += 2;
            continue;
        }
        if (c == quote) {
            if (doubledEscape && i + 1 < n && line.at(i + 1) == quote) {
                i += 2;
                continue;
            }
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

int scanNumber(const QString &line, int start)
{
    const int n = line.size();
    int j = start;
    if (j < n && (line.at(j) == QLatin1Char('-') || line.at(j) == QLatin1Char('+')))
        ++j;
    while (j < n && (line.at(j).isDigit() || line.at(j) == QLatin1Char('.')
                     || line.at(j) == QLatin1Char('_') || line.at(j) == QLatin1Char('e')
                     || line.at(j) == QLatin1Char('E') || line.at(j) == QLatin1Char('x')
                     || line.at(j) == QLatin1Char('X') || line.at(j) == QLatin1Char('a')
                     || line.at(j) == QLatin1Char('b') || line.at(j) == QLatin1Char('c')
                     || line.at(j) == QLatin1Char('d') || line.at(j) == QLatin1Char('f')
                     || line.at(j) == QLatin1Char('A') || line.at(j) == QLatin1Char('B')
                     || line.at(j) == QLatin1Char('C') || line.at(j) == QLatin1Char('D')
                     || line.at(j) == QLatin1Char('F')
                     || ((line.at(j) == QLatin1Char('-') || line.at(j) == QLatin1Char('+'))
                         && j > start && (line.at(j - 1) == QLatin1Char('e')
                                          || line.at(j - 1) == QLatin1Char('E'))))) {
        ++j;
    }
    return j;
}

const QSet<QString> &yamlKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("null"),
        QStringLiteral("yes"), QStringLiteral("no"), QStringLiteral("on"),
        QStringLiteral("off"), QStringLiteral("~"), QStringLiteral("True"),
        QStringLiteral("False"), QStringLiteral("Null")
    };
    return words;
}

const QSet<QString> &tomlKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("inf"),
        QStringLiteral("nan")
    };
    return words;
}

// JSON and JSONC.
LexerState lexJsonLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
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
    }

    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('/') && i + 1 < n && line.at(i + 1) == QLatin1Char('/')) {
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
        if (c == QLatin1Char('"')) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, false, &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            continue;
        }
        if (c.isDigit() || (c == QLatin1Char('-') && i + 1 < n && line.at(i + 1).isDigit())) {
            const int end = scanNumber(line, i);
            appendToken(tokens, i, end - i, TokenKind::Number);
            i = end;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            if (word == QStringLiteral("true") || word == QStringLiteral("false")
                || word == QStringLiteral("null")) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            }
            i = j;
            continue;
        }
        if (QStringLiteral("{}[],:").contains(c)) {
            appendToken(tokens, i, 1, TokenKind::Operator);
            ++i;
            continue;
        }
        if (isOperatorChar(c)) {
            appendOperatorRun(line, &i, tokens);
            continue;
        }
        ++i;
    }
    return state;
}

// YAML: mode 1 = block scalar; aux = parent indentation; flags = 0 literal, 1 folded.
LexerState lexYamlLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1) {
        const QString trimmed = line.trimmed();
        int leading = 0;
        while (leading < n && line.at(leading) == QLatin1Char(' '))
            ++leading;
        if (!trimmed.isEmpty() && leading <= static_cast<int>(state.aux)) {
            state = LexerState{};
        } else {
            appendToken(tokens, 0, n, TokenKind::String);
            return state;
        }
    }

    int leading = 0;
    while (leading < n && line.at(leading) == QLatin1Char(' '))
        ++leading;

    if (leading + 2 < n && line.mid(leading, 3) == QStringLiteral("---")) {
        appendToken(tokens, leading, 3, TokenKind::Keyword);
        i = leading + 3;
    } else if (leading + 2 < n && line.mid(leading, 3) == QStringLiteral("...")) {
        appendToken(tokens, leading, 3, TokenKind::Keyword);
        i = leading + 3;
    } else {
        i = leading;
    }

    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('#') && (i == 0 || isSpace(line.at(i - 1)))) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, c == QLatin1Char('\''), &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            continue;
        }
        if (c == QLatin1Char('&') || c == QLatin1Char('*') || c == QLatin1Char('!')) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('-')
                             || line.at(j) == QLatin1Char(':') || line.at(j) == QLatin1Char('/')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Type);
            i = j;
            continue;
        }
        if (c == QLatin1Char('|') || c == QLatin1Char('>')) {
            int j = i + 1;
            if (j < n && (line.at(j) == QLatin1Char('+') || line.at(j) == QLatin1Char('-')))
                ++j;
            while (j < n && line.at(j).isDigit())
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Operator);
            state.mode = 1;
            state.aux = static_cast<quint8>(qMin(leading, 255));
            state.flags = c == QLatin1Char('>') ? 1 : 0;
            const int comment = line.indexOf(QLatin1Char('#'), j);
            if (comment > j && isSpace(line.at(comment - 1))) {
                appendToken(tokens, comment, n - comment, TokenKind::Comment);
            }
            return state;
        }
        if (c.isDigit() || (c == QLatin1Char('-') && i + 1 < n && line.at(i + 1).isDigit())) {
            const int end = scanNumber(line, i);
            appendToken(tokens, i, end - i, TokenKind::Number);
            i = end;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('-')
                             || line.at(j) == QLatin1Char('.')))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (next < n && line.at(next) == QLatin1Char(':')) {
                appendToken(tokens, i, j - i, TokenKind::Tag);
            } else if (yamlKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            }
            i = j;
            continue;
        }
        if (QStringLiteral(":-?[]{},@`").contains(c)) {
            appendToken(tokens, i, 1, TokenKind::Operator);
            ++i;
            continue;
        }
        ++i;
    }
    return state;
}

// TOML: mode 1 = """ multiline basic, mode 2 = ''' multiline literal.
LexerState lexTomlLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1 || state.mode == 2) {
        const QString close = state.mode == 1 ? QStringLiteral("\"\"\"") : QStringLiteral("'''");
        const int end = line.indexOf(close);
        if (end < 0) {
            appendToken(tokens, 0, n, TokenKind::String);
            return state;
        }
        appendToken(tokens, 0, end + 3, TokenKind::String);
        state = LexerState{};
        i = end + 3;
    }

    int leading = 0;
    while (leading < n && line.at(leading) == QLatin1Char(' '))
        ++leading;

    if (i == 0 && leading < n && line.at(leading) == QLatin1Char('[')) {
        int end = leading + 1;
        if (end < n && line.at(end) == QLatin1Char('['))
            ++end;
        while (end < n && line.at(end) != QLatin1Char(']'))
            ++end;
        if (end < n) {
            if (end + 1 < n && line.at(end + 1) == QLatin1Char(']'))
                ++end;
            appendToken(tokens, leading, end + 1 - leading, TokenKind::Tag);
            i = end + 1;
        }
    }

    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('#')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            const bool triple = i + 2 < n && line.at(i + 1) == c && line.at(i + 2) == c;
            if (triple) {
                const QString close = c == QLatin1Char('"') ? QStringLiteral("\"\"\"")
                                                             : QStringLiteral("'''");
                const int end = line.indexOf(close, i + 3);
                if (end < 0) {
                    appendToken(tokens, i, n - i, TokenKind::String);
                    state.mode = c == QLatin1Char('"') ? 1 : 2;
                    return state;
                }
                appendToken(tokens, i, end + 3 - i, TokenKind::String);
                i = end + 3;
                continue;
            }
            bool closed = false;
            const int end = scanQuoted(line, i, c, c == QLatin1Char('\''), &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            continue;
        }
        if (c.isDigit() || (c == QLatin1Char('-') && i + 1 < n && line.at(i + 1).isDigit())
            || (c == QLatin1Char('+') && i + 1 < n && line.at(i + 1).isDigit())) {
            int j = i + 1;
            while (j < n && (line.at(j).isLetterOrNumber() || line.at(j) == QLatin1Char('_')
                             || line.at(j) == QLatin1Char('.') || line.at(j) == QLatin1Char(':')
                             || line.at(j) == QLatin1Char('-') || line.at(j) == QLatin1Char('+')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('-')
                             || line.at(j) == QLatin1Char('.')))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (next < n && line.at(next) == QLatin1Char('=')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            } else if (tomlKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            }
            i = j;
            continue;
        }
        if (QStringLiteral("=.,[]{}").contains(c)) {
            appendToken(tokens, i, 1, TokenKind::Operator);
            ++i;
            continue;
        }
        if (isOperatorChar(c)) {
            appendOperatorRun(line, &i, tokens);
            continue;
        }
        ++i;
    }
    return state;
}

LexerState lexIniLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    Q_UNUSED(inputState);
    const int n = line.size();
    int leading = 0;
    while (leading < n && isSpace(line.at(leading)))
        ++leading;
    if (leading >= n)
        return LexerState{};

    if (line.at(leading) == QLatin1Char(';') || line.at(leading) == QLatin1Char('#')) {
        appendToken(tokens, leading, n - leading, TokenKind::Comment);
        return LexerState{};
    }
    if (line.at(leading) == QLatin1Char('[')) {
        const int end = line.indexOf(QLatin1Char(']'), leading + 1);
        if (end >= 0) {
            appendToken(tokens, leading, end + 1 - leading, TokenKind::Tag);
            return LexerState{};
        }
    }

    int i = leading;
    int keyEnd = i;
    while (keyEnd < n && line.at(keyEnd) != QLatin1Char('=') && line.at(keyEnd) != QLatin1Char(':'))
        ++keyEnd;
    if (keyEnd < n) {
        int trimmedEnd = keyEnd;
        while (trimmedEnd > i && isSpace(line.at(trimmedEnd - 1)))
            --trimmedEnd;
        if (trimmedEnd > i)
            appendToken(tokens, i, trimmedEnd - i, TokenKind::Function);
        appendToken(tokens, keyEnd, 1, TokenKind::Operator);
        i = keyEnd + 1;
    }

    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if ((c == QLatin1Char(';') || c == QLatin1Char('#'))
            && (i == 0 || isSpace(line.at(i - 1)))) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, c == QLatin1Char('\''), &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            continue;
        }
        if (c.isDigit()) {
            const int end = scanNumber(line, i);
            appendToken(tokens, i, end - i, TokenKind::Number);
            i = end;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i).toLower();
            if (word == QStringLiteral("true") || word == QStringLiteral("false")
                || word == QStringLiteral("yes") || word == QStringLiteral("no")
                || word == QStringLiteral("on") || word == QStringLiteral("off")) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            }
            i = j;
            continue;
        }
        ++i;
    }
    return LexerState{};
}

} // namespace

namespace LexerDetail {

LexerState lexJson(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexJsonLine(line, state, tokens);
}

LexerState lexYaml(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexYamlLine(line, state, tokens);
}

LexerState lexToml(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexTomlLine(line, state, tokens);
}

LexerState lexIni(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexIniLine(line, state, tokens);
}

} // namespace LexerDetail
