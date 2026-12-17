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
    static const QString chars = QStringLiteral("+-*/%=<>!&|^~?:;,.(){}[]@#\\$");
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

int findClosingQuote(const QString &line, int start, QChar quote, bool allowEscape)
{
    const int n = line.size();
    int i = start + 1;
    while (i < n) {
        const QChar c = line.at(i);
        if (allowEscape && c == QLatin1Char('\\') && i + 1 < n) {
            i += 2;
            continue;
        }
        if (c == quote)
            return i;
        ++i;
    }
    return -1;
}

const QSet<QString> &pythonKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("False"), QStringLiteral("None"), QStringLiteral("True"),
        QStringLiteral("and"), QStringLiteral("as"), QStringLiteral("assert"),
        QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("break"),
        QStringLiteral("class"), QStringLiteral("continue"), QStringLiteral("def"),
        QStringLiteral("del"), QStringLiteral("elif"), QStringLiteral("else"),
        QStringLiteral("except"), QStringLiteral("finally"), QStringLiteral("for"),
        QStringLiteral("from"), QStringLiteral("global"), QStringLiteral("if"),
        QStringLiteral("import"), QStringLiteral("in"), QStringLiteral("is"),
        QStringLiteral("lambda"), QStringLiteral("nonlocal"), QStringLiteral("not"),
        QStringLiteral("or"), QStringLiteral("pass"), QStringLiteral("raise"),
        QStringLiteral("return"), QStringLiteral("try"), QStringLiteral("while"),
        QStringLiteral("with"), QStringLiteral("yield")
    };
    return words;
}

const QSet<QString> &pythonTypes()
{
    static const QSet<QString> words{
        QStringLiteral("bool"), QStringLiteral("bytes"), QStringLiteral("complex"),
        QStringLiteral("dict"), QStringLiteral("float"), QStringLiteral("frozenset"),
        QStringLiteral("int"), QStringLiteral("list"), QStringLiteral("object"),
        QStringLiteral("set"), QStringLiteral("str"), QStringLiteral("tuple"),
        QStringLiteral("type"), QStringLiteral("Exception"), QStringLiteral("self"),
        QStringLiteral("cls"), QStringLiteral("print"), QStringLiteral("len"),
        QStringLiteral("range"), QStringLiteral("open"), QStringLiteral("super")
    };
    return words;
}

const QSet<QString> &rubyKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("BEGIN"), QStringLiteral("END"), QStringLiteral("alias"),
        QStringLiteral("and"), QStringLiteral("begin"), QStringLiteral("break"),
        QStringLiteral("case"), QStringLiteral("class"), QStringLiteral("def"),
        QStringLiteral("defined?"), QStringLiteral("do"), QStringLiteral("else"),
        QStringLiteral("elsif"), QStringLiteral("end"), QStringLiteral("ensure"),
        QStringLiteral("false"), QStringLiteral("for"), QStringLiteral("if"),
        QStringLiteral("in"), QStringLiteral("module"), QStringLiteral("next"),
        QStringLiteral("nil"), QStringLiteral("not"), QStringLiteral("or"),
        QStringLiteral("redo"), QStringLiteral("rescue"), QStringLiteral("retry"),
        QStringLiteral("return"), QStringLiteral("self"), QStringLiteral("super"),
        QStringLiteral("then"), QStringLiteral("true"), QStringLiteral("undef"),
        QStringLiteral("unless"), QStringLiteral("until"), QStringLiteral("when"),
        QStringLiteral("while"), QStringLiteral("yield"), QStringLiteral("require"),
        QStringLiteral("include"), QStringLiteral("attr_reader"), QStringLiteral("attr_writer"),
        QStringLiteral("attr_accessor")
    };
    return words;
}

const QSet<QString> &shellKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("if"), QStringLiteral("then"), QStringLiteral("else"),
        QStringLiteral("elif"), QStringLiteral("fi"), QStringLiteral("for"),
        QStringLiteral("while"), QStringLiteral("until"), QStringLiteral("do"),
        QStringLiteral("done"), QStringLiteral("case"), QStringLiteral("esac"),
        QStringLiteral("in"), QStringLiteral("function"), QStringLiteral("select"),
        QStringLiteral("time"), QStringLiteral("coproc"), QStringLiteral("return"),
        QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("local"),
        QStringLiteral("export"), QStringLiteral("readonly"), QStringLiteral("declare"),
        QStringLiteral("typeset"), QStringLiteral("unset"), QStringLiteral("shift")
    };
    return words;
}

const QSet<QString> &shellBuiltins()
{
    static const QSet<QString> words{
        QStringLiteral("echo"), QStringLiteral("cd"), QStringLiteral("pwd"),
        QStringLiteral("read"), QStringLiteral("printf"), QStringLiteral("source"),
        QStringLiteral("alias"), QStringLiteral("eval"), QStringLiteral("exec"),
        QStringLiteral("exit"), QStringLiteral("test"), QStringLiteral("set"),
        QStringLiteral("trap"), QStringLiteral("umask"), QStringLiteral("wait"),
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("command"),
        QStringLiteral("type"), QStringLiteral("hash"), QStringLiteral("jobs"),
        QStringLiteral("fg"), QStringLiteral("bg"), QStringLiteral("kill")
    };
    return words;
}

const QSet<QString> &luaKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("and"), QStringLiteral("break"), QStringLiteral("do"),
        QStringLiteral("else"), QStringLiteral("elseif"), QStringLiteral("end"),
        QStringLiteral("false"), QStringLiteral("for"), QStringLiteral("function"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("in"),
        QStringLiteral("local"), QStringLiteral("nil"), QStringLiteral("not"),
        QStringLiteral("or"), QStringLiteral("repeat"), QStringLiteral("return"),
        QStringLiteral("then"), QStringLiteral("true"), QStringLiteral("until"),
        QStringLiteral("while")
    };
    return words;
}

const QSet<QString> &luaBuiltins()
{
    static const QSet<QString> words{
        QStringLiteral("assert"), QStringLiteral("collectgarbage"), QStringLiteral("dofile"),
        QStringLiteral("error"), QStringLiteral("getmetatable"), QStringLiteral("ipairs"),
        QStringLiteral("load"), QStringLiteral("loadfile"), QStringLiteral("next"),
        QStringLiteral("pairs"), QStringLiteral("pcall"), QStringLiteral("print"),
        QStringLiteral("rawequal"), QStringLiteral("rawget"), QStringLiteral("rawlen"),
        QStringLiteral("rawset"), QStringLiteral("require"), QStringLiteral("select"),
        QStringLiteral("setmetatable"), QStringLiteral("tonumber"), QStringLiteral("tostring"),
        QStringLiteral("type"), QStringLiteral("xpcall"), QStringLiteral("math"),
        QStringLiteral("string"), QStringLiteral("table"), QStringLiteral("io"),
        QStringLiteral("os"), QStringLiteral("coroutine"), QStringLiteral("utf8")
    };
    return words;
}

// Python triple string state: mode 1 = ''', mode 2 = """.
LexerState lexPythonLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1 || state.mode == 2) {
        const QString close = state.mode == 1 ? QStringLiteral("'''") : QStringLiteral("\"\"\"");
        int end = -1;
        int from = 0;
        while (from < n) {
            const int found = line.indexOf(close, from);
            if (found < 0)
                break;
            int backslashes = 0;
            for (int k = found - 1; k >= 0 && line.at(k) == QLatin1Char('\\'); --k)
                ++backslashes;
            if (backslashes % 2 == 0) {
                end = found;
                break;
            }
            from = found + 1;
        }
        if (end < 0) {
            appendToken(tokens, 0, n, TokenKind::String);
            return state;
        }
        appendToken(tokens, 0, end + 3, TokenKind::String);
        state = LexerState{};
        i = end + 3;
    }

    int expectName = 0; // 1 = def -> Function, 2 = class -> Type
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
        if (c == QLatin1Char('@')) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('.')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Function);
            i = j;
            continue;
        }

        // String prefixes: r, b, f, u combinations up to two letters.
        int quotePos = -1;
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            quotePos = i;
        } else if (QStringLiteral("rbfuRBFU").contains(c)) {
            int j = i;
            while (j < n && j - i < 2 && QStringLiteral("rbfuRBFU").contains(line.at(j)))
                ++j;
            if (j < n && (line.at(j) == QLatin1Char('\'') || line.at(j) == QLatin1Char('"')))
                quotePos = j;
        }
        if (quotePos >= 0) {
            const QChar quote = line.at(quotePos);
            const bool triple = quotePos + 2 < n && line.at(quotePos + 1) == quote
                                && line.at(quotePos + 2) == quote;
            if (triple) {
                const QString close = quote == QLatin1Char('\'') ? QStringLiteral("'''")
                                                                  : QStringLiteral("\"\"\"");
                const int end = line.indexOf(close, quotePos + 3);
                if (end < 0) {
                    appendToken(tokens, i, n - i, TokenKind::String);
                    state.mode = quote == QLatin1Char('\'') ? 1 : 2;
                    return state;
                }
                appendToken(tokens, i, end + 3 - i, TokenKind::String);
                i = end + 3;
                continue;
            }
            const int end = findClosingQuote(line, quotePos, quote, true);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::String);
                break;
            }
            appendToken(tokens, i, end + 1 - i, TokenKind::String);
            i = end + 1;
            continue;
        }

        if (c.isDigit()) {
            int j = i + 1;
            if (line.mid(i, 2).toLower() == QStringLiteral("0x"))
                j = i + 2;
            while (j < n && (line.at(j).isLetterOrNumber() || line.at(j) == QLatin1Char('_')
                             || line.at(j) == QLatin1Char('.')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }

        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (expectName == 1) {
                appendToken(tokens, i, j - i, TokenKind::Function);
                expectName = 0;
            } else if (expectName == 2) {
                appendToken(tokens, i, j - i, TokenKind::Type);
                expectName = 0;
            } else if (pythonKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
                if (word == QStringLiteral("def"))
                    expectName = 1;
                else if (word == QStringLiteral("class"))
                    expectName = 2;
            } else if (pythonTypes().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (next < n && line.at(next) == QLatin1Char('(')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            }
            i = j;
            continue;
        }

        if (isOperatorChar(c)) {
            if (c == QLatin1Char('$')) {
                ++i;
                continue;
            }
            appendOperatorRun(line, &i, tokens);
            continue;
        }
        ++i;
    }
    return state;
}

LexerState lexRubyLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    if (state.mode == 1) {
        appendToken(tokens, 0, n, TokenKind::Comment);
        if (line.startsWith(QStringLiteral("=end")))
            return LexerState{};
        return state;
    }
    if (line.startsWith(QStringLiteral("=begin"))) {
        appendToken(tokens, 0, n, TokenKind::Comment);
        state.mode = 1;
        return state;
    }

    int i = 0;
    int expectName = 0; // 1 def, 2 class/module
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
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            const int end = findClosingQuote(line, i, c, c == QLatin1Char('"'));
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::String);
                break;
            }
            appendToken(tokens, i, end + 1 - i, TokenKind::String);
            i = end + 1;
            continue;
        }
        if (c == QLatin1Char(':') && i + 1 < n && isIdentifierStart(line.at(i + 1))
            && !(i + 1 < n && line.at(i + 1) == QLatin1Char(':'))) {
            int j = i + 2;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Markup);
            i = j;
            continue;
        }
        if ((c == QLatin1Char('@') || c == QLatin1Char('$')) && i + 1 < n
            && (isIdentifierStart(line.at(i + 1)) || line.at(i + 1) == QLatin1Char('@'))) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('@')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Type);
            i = j;
            continue;
        }
        if (c.isDigit()) {
            int j = i + 1;
            while (j < n && (line.at(j).isLetterOrNumber() || line.at(j) == QLatin1Char('_')
                             || line.at(j) == QLatin1Char('.')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('?')
                             || line.at(j) == QLatin1Char('!')))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (expectName == 1) {
                appendToken(tokens, i, j - i, TokenKind::Function);
                expectName = 0;
            } else if (expectName == 2) {
                appendToken(tokens, i, j - i, TokenKind::Type);
                expectName = 0;
            } else if (rubyKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
                if (word == QStringLiteral("def"))
                    expectName = 1;
                else if (word == QStringLiteral("class") || word == QStringLiteral("module"))
                    expectName = 2;
            } else if (!word.isEmpty() && word.at(0).isUpper()) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (next < n && line.at(next) == QLatin1Char('(')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            }
            i = j;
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

LexerState lexShellLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1 || state.mode == 2) {
        const QChar quote = state.mode == 1 ? QLatin1Char('\'') : QLatin1Char('"');
        int end = -1;
        if (state.mode == 1) {
            end = line.indexOf(quote);
        } else {
            int j = 0;
            while (j < n) {
                if (line.at(j) == QLatin1Char('\\') && j + 1 < n) {
                    j += 2;
                    continue;
                }
                if (line.at(j) == quote) {
                    end = j;
                    break;
                }
                ++j;
            }
        }
        if (end < 0) {
            appendToken(tokens, 0, n, TokenKind::String);
            return state;
        }
        appendToken(tokens, 0, end + 1, TokenKind::String);
        state = LexerState{};
        i = end + 1;
    }

    int expectFunctionName = 0;
    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        const bool tokenStart = i == 0 || isSpace(line.at(i - 1))
                                || QStringLiteral(";|&(){}").contains(line.at(i - 1));
        if (c == QLatin1Char('#') && tokenStart) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('\'')) {
            const int end = line.indexOf(c, i + 1);
            appendToken(tokens, i, end < 0 ? n - i : end + 1 - i, TokenKind::String);
            if (end < 0) {
                state.mode = 1;
                return state;
            }
            i = end + 1;
            continue;
        }
        if (c == QLatin1Char('"')) {
            int j = i + 1;
            bool closed = false;
            while (j < n) {
                if (line.at(j) == QLatin1Char('\\') && j + 1 < n) {
                    j += 2;
                    continue;
                }
                if (line.at(j) == QLatin1Char('"')) {
                    closed = true;
                    ++j;
                    break;
                }
                ++j;
            }
            appendToken(tokens, i, j - i, TokenKind::String);
            if (!closed) {
                state.mode = 2;
                return state;
            }
            i = j;
            continue;
        }
        if (c == QLatin1Char('\\') && i + 1 < n) {
            appendToken(tokens, i, 2, TokenKind::String);
            i += 2;
            continue;
        }
        if (c == QLatin1Char('$')) {
            int j = i + 1;
            if (j < n && line.at(j) == QLatin1Char('{')) {
                ++j;
                while (j < n && line.at(j) != QLatin1Char('}'))
                    ++j;
                if (j < n)
                    ++j;
            } else if (j < n && line.at(j) == QLatin1Char('(')) {
                ++j;
            } else if (j < n && (isIdentifierStart(line.at(j)) || line.at(j).isDigit()
                                 || QStringLiteral("?#@*$!-").contains(line.at(j)))) {
                ++j;
                while (j < n && isIdentifierPart(line.at(j)))
                    ++j;
            }
            appendToken(tokens, i, j - i, TokenKind::Type);
            i = j;
            continue;
        }
        if (c.isDigit()) {
            int j = i + 1;
            while (j < n && (line.at(j).isDigit() || line.at(j) == QLatin1Char('.')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            if (expectFunctionName == 1) {
                appendToken(tokens, i, j - i, TokenKind::Function);
                expectFunctionName = 0;
            } else if (shellKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
                if (word == QStringLiteral("function"))
                    expectFunctionName = 1;
            } else if (shellBuiltins().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (j < n && line.at(j) == QLatin1Char('=')) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (tokenStart && j < n
                       && (isSpace(line.at(j)) || QStringLiteral(";|&<>").contains(line.at(j)))) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            }
            i = j;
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

int detectLuaLongBracket(const QString &line, int start, int *contentStart)
{
    if (start >= line.size() || line.at(start) != QLatin1Char('['))
        return -1;
    int j = start + 1;
    while (j < line.size() && line.at(j) == QLatin1Char('='))
        ++j;
    if (j < line.size() && line.at(j) == QLatin1Char('[')) {
        if (contentStart)
            *contentStart = j + 1;
        return j - start - 1; // number of '='
    }
    return -1;
}

int findLuaLongClose(const QString &line, int start, int level)
{
    const QString close = QStringLiteral("]") + QString(level, QLatin1Char('=')) + QStringLiteral("]");
    return line.indexOf(close, start);
}

LexerState lexLuaLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == 1 || state.mode == 2) {
        const int end = findLuaLongClose(line, 0, state.aux);
        if (end < 0) {
            appendToken(tokens, 0, n, state.mode == 1 ? TokenKind::Comment : TokenKind::String);
            return state;
        }
        const int closeLen = static_cast<int>(state.aux) + 2;
        appendToken(tokens, 0, end + closeLen,
                    state.mode == 1 ? TokenKind::Comment : TokenKind::String);
        state = LexerState{};
        i = end + closeLen;
    }

    int expectFunctionName = 0;
    while (i < n) {
        const QChar c = line.at(i);
        if (isSpace(c)) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('-') && i + 1 < n && line.at(i + 1) == QLatin1Char('-')) {
            int contentStart = 0;
            const int level = detectLuaLongBracket(line, i + 2, &contentStart);
            if (level >= 0) {
                const int end = findLuaLongClose(line, contentStart, level);
                if (end < 0) {
                    appendToken(tokens, i, n - i, TokenKind::Comment);
                    state.mode = 1;
                    state.aux = static_cast<quint8>(qMin(level, 255));
                    return state;
                }
                const int closeLen = level + 2;
                appendToken(tokens, i, end + closeLen - i, TokenKind::Comment);
                i = end + closeLen;
                continue;
            }
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            const int end = findClosingQuote(line, i, c, true);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::String);
                break;
            }
            appendToken(tokens, i, end + 1 - i, TokenKind::String);
            i = end + 1;
            continue;
        }
        if (c == QLatin1Char('[')) {
            int contentStart = 0;
            const int level = detectLuaLongBracket(line, i, &contentStart);
            if (level >= 0) {
                const int end = findLuaLongClose(line, contentStart, level);
                if (end < 0) {
                    appendToken(tokens, i, n - i, TokenKind::String);
                    state.mode = 2;
                    state.aux = static_cast<quint8>(qMin(level, 255));
                    return state;
                }
                const int closeLen = level + 2;
                appendToken(tokens, i, end + closeLen - i, TokenKind::String);
                i = end + closeLen;
                continue;
            }
        }
        if (c.isDigit()) {
            int j = i + 1;
            if (line.mid(i, 2).toLower() == QStringLiteral("0x"))
                j = i + 2;
            while (j < n && (line.at(j).isLetterOrNumber() || line.at(j) == QLatin1Char('.')
                             || line.at(j) == QLatin1Char('_') || line.at(j) == QLatin1Char('+')
                             || line.at(j) == QLatin1Char('-')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (expectFunctionName == 1) {
                appendToken(tokens, i, j - i, TokenKind::Function);
                expectFunctionName = 0;
            } else if (luaKeywords().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
                if (word == QStringLiteral("function"))
                    expectFunctionName = 1;
            } else if (luaBuiltins().contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (next < n && (line.at(next) == QLatin1Char('(') || line.at(next) == QLatin1Char('{')
                                    || line.at(next) == QLatin1Char('"'))) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            }
            i = j;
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

} // namespace

namespace LexerDetail {

LexerState lexPython(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexPythonLine(line, state, tokens);
}

LexerState lexRuby(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexRubyLine(line, state, tokens);
}

LexerState lexShell(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexShellLine(line, state, tokens);
}

LexerState lexLua(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexLuaLine(line, state, tokens);
}

} // namespace LexerDetail
