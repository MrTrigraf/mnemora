#include "lexer.h"

#include <QString>

namespace {

bool isSpace(QChar c)
{
    return c.isSpace();
}

constexpr quint16 MarkupModeNormal = 0;
constexpr quint16 MarkupModeComment = 1;
constexpr quint16 MarkupModeCdata = 2;
constexpr quint16 MarkupModePi = 3;
constexpr quint16 MarkupModeTag = 4;
constexpr quint16 MarkupModeAttrQuote = 5;
constexpr quint16 MarkupModeRawScript = 6;
constexpr quint16 MarkupModeRawStyle = 7;
constexpr quint16 MarkupModeDeclaration = 8;

constexpr quint8 MarkupFlagNameRead = 1;
constexpr quint8 MarkupPendingMask = 6;
constexpr quint8 MarkupPendingScript = 2;
constexpr quint8 MarkupPendingStyle = 4;
constexpr quint8 MarkupFlagClosing = 8;

bool isTagNameStart(QChar c)
{
    return c.isLetter() || c == QLatin1Char('_') || c == QLatin1Char(':');
}

bool isTagNamePart(QChar c)
{
    return isIdentifierPart(c) || c == QLatin1Char('-') || c == QLatin1Char(':')
           || c == QLatin1Char('.');
}

int scanQuoted(const QString &line, int start, QChar quote, bool *closed)
{
    const int n = line.size();
    int i = start + 1;
    while (i < n) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('\\') && i + 1 < n) {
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

LexerState lexMarkupLine(const QString &line, const LexerState &inputState,
                         QVector<Token> *tokens, bool html)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    while (i < n) {
        if (state.mode == MarkupModeComment) {
            const int end = line.indexOf(QStringLiteral("-->"), i);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Comment);
                return state;
            }
            appendToken(tokens, i, end + 3 - i, TokenKind::Comment);
            i = end + 3;
            state = LexerState{};
            continue;
        }
        if (state.mode == MarkupModeCdata) {
            const int end = line.indexOf(QStringLiteral("]]>"), i);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::String);
                return state;
            }
            appendToken(tokens, i, end + 3 - i, TokenKind::String);
            i = end + 3;
            state = LexerState{};
            continue;
        }
        if (state.mode == MarkupModePi) {
            const int end = line.indexOf(QStringLiteral("?>"), i);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Markup);
                return state;
            }
            appendToken(tokens, i, end + 2 - i, TokenKind::Markup);
            i = end + 2;
            state = LexerState{};
            continue;
        }
        if (state.mode == MarkupModeDeclaration) {
            const int end = line.indexOf(QLatin1Char('>'), i);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Markup);
                return state;
            }
            appendToken(tokens, i, end + 1 - i, TokenKind::Markup);
            i = end + 1;
            state = LexerState{};
            continue;
        }
        if (state.mode == MarkupModeAttrQuote) {
            const QChar quote = static_cast<QChar>(state.aux);
            bool closed = false;
            const int end = scanQuoted(line, i - 1, quote, &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            if (!closed)
                return state;
            state.mode = MarkupModeTag;
            state.aux = 0;
            continue;
        }
        if (state.mode == MarkupModeRawScript || state.mode == MarkupModeRawStyle) {
            const QString lower = line.toLower();
            const QString needle = state.mode == MarkupModeRawScript ? QStringLiteral("</script")
                                                                      : QStringLiteral("</style");
            const int end = lower.indexOf(needle, i);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Code);
                return state;
            }
            if (end > i)
                appendToken(tokens, i, end - i, TokenKind::Code);
            i = end;
            state = LexerState{};
            continue;
        }

        if (state.mode == MarkupModeTag) {
            if (i >= n)
                return state;
            const QChar c = line.at(i);
            if (isSpace(c)) {
                ++i;
                continue;
            }
            if (c == QLatin1Char('>')) {
                appendToken(tokens, i, 1, TokenKind::Operator);
                const bool closing = (state.flags & MarkupFlagClosing) != 0;
                const quint8 pending = state.flags & MarkupPendingMask;
                if (html && !closing && pending != 0) {
                    state.mode = pending == MarkupPendingScript ? MarkupModeRawScript
                                                                 : MarkupModeRawStyle;
                    state.flags = 0;
                    state.aux = 0;
                } else {
                    state = LexerState{};
                }
                ++i;
                continue;
            }
            if (c == QLatin1Char('/') && i + 1 < n && line.at(i + 1) == QLatin1Char('>')) {
                appendToken(tokens, i, 2, TokenKind::Operator);
                state = LexerState{};
                i += 2;
                continue;
            }
            if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                bool closed = false;
                const int end = scanQuoted(line, i, c, &closed);
                appendToken(tokens, i, end - i, TokenKind::String);
                if (!closed) {
                    state.mode = MarkupModeAttrQuote;
                    state.aux = static_cast<quint8>(c.unicode() & 0xFF);
                    return state;
                }
                i = end;
                continue;
            }
            if (c == QLatin1Char('=')) {
                appendToken(tokens, i, 1, TokenKind::Operator);
                ++i;
                continue;
            }
            if (isTagNameStart(c) || c == QLatin1Char('-')) {
                int j = i + 1;
                while (j < n && isTagNamePart(line.at(j)))
                    ++j;
                appendToken(tokens, i, j - i, TokenKind::Function);
                i = j;
                continue;
            }
            if (QStringLiteral("[]/.@#").contains(c)) {
                appendToken(tokens, i, 1, TokenKind::Operator);
                ++i;
                continue;
            }
            ++i;
            continue;
        }

        // Normal text mode.
        const QChar c = line.at(i);
        if (c == QLatin1Char('&')) {
            int j = i + 1;
            while (j < n && j - i < 32 && line.at(j) != QLatin1Char(';')
                   && !isSpace(line.at(j)))
                ++j;
            if (j < n && line.at(j) == QLatin1Char(';')) {
                appendToken(tokens, i, j + 1 - i, TokenKind::Markup);
                i = j + 1;
                continue;
            }
            ++i;
            continue;
        }
        if (c != QLatin1Char('<')) {
            ++i;
            continue;
        }

        if (line.mid(i, 4) == QStringLiteral("<!--")) {
            const int end = line.indexOf(QStringLiteral("-->"), i + 4);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Comment);
                state.mode = MarkupModeComment;
                return state;
            }
            appendToken(tokens, i, end + 3 - i, TokenKind::Comment);
            i = end + 3;
            continue;
        }
        if (line.mid(i, 9) == QStringLiteral("<![CDATA[")) {
            const int end = line.indexOf(QStringLiteral("]]>"), i + 9);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::String);
                state.mode = MarkupModeCdata;
                return state;
            }
            appendToken(tokens, i, end + 3 - i, TokenKind::String);
            i = end + 3;
            continue;
        }
        if (i + 1 < n && line.at(i + 1) == QLatin1Char('?')) {
            const int end = line.indexOf(QStringLiteral("?>"), i + 2);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Markup);
                state.mode = MarkupModePi;
                return state;
            }
            appendToken(tokens, i, end + 2 - i, TokenKind::Markup);
            i = end + 2;
            continue;
        }
        if (i + 1 < n && line.at(i + 1) == QLatin1Char('!')) {
            const int end = line.indexOf(QLatin1Char('>'), i + 2);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Markup);
                state.mode = MarkupModeDeclaration;
                return state;
            }
            appendToken(tokens, i, end + 1 - i, TokenKind::Markup);
            i = end + 1;
            continue;
        }

        const bool closing = i + 1 < n && line.at(i + 1) == QLatin1Char('/');
        const int nameStart = i + (closing ? 2 : 1);
        if (nameStart < n && (isTagNameStart(line.at(nameStart)))) {
            appendToken(tokens, i, closing ? 2 : 1, TokenKind::Operator);
            int j = nameStart + 1;
            while (j < n && isTagNamePart(line.at(j)))
                ++j;
            const QString name = line.mid(nameStart, j - nameStart);
            appendToken(tokens, nameStart, j - nameStart, TokenKind::Tag);
            state.mode = MarkupModeTag;
            state.flags = MarkupFlagNameRead;
            if (closing)
                state.flags |= MarkupFlagClosing;
            if (html && !closing) {
                const QString lower = name.toLower();
                if (lower == QStringLiteral("script"))
                    state.flags |= MarkupPendingScript;
                else if (lower == QStringLiteral("style"))
                    state.flags |= MarkupPendingStyle;
            }
            i = j;
            continue;
        }

        appendToken(tokens, i, 1, TokenKind::Operator);
        ++i;
    }

    return state;
}

bool isCssIdentChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_')
           || c.unicode() >= 0x80;
}

LexerState lexCssLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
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
    } else if (state.mode == 2 || state.mode == 3) {
        const QChar quote = state.mode == 2 ? QLatin1Char('\'') : QLatin1Char('"');
        bool closed = false;
        const int end = scanQuoted(line, -1, quote, &closed);
        appendToken(tokens, 0, end, TokenKind::String);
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
        if (c == QLatin1Char('/') && i + 1 < n && line.at(i + 1) == QLatin1Char('/')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            if (!closed) {
                state.mode = c == QLatin1Char('\'') ? 2 : 3;
                return state;
            }
            i = end;
            continue;
        }
        if (c == QLatin1Char('#')) {
            int j = i + 1;
            while (j < n && line.at(j).isLetterOrNumber())
                ++j;
            if (j > i + 1 && (j - i - 1 == 3 || j - i - 1 == 4 || j - i - 1 == 6
                              || j - i - 1 == 8)) {
                appendToken(tokens, i, j - i, TokenKind::Number);
                i = j;
                continue;
            }
            appendToken(tokens, i, 1, TokenKind::Operator);
            ++i;
            continue;
        }
        if (c == QLatin1Char('@') && i + 1 < n && (isCssIdentChar(line.at(i + 1))
                                                    || line.at(i + 1) == QLatin1Char('-'))) {
            int j = i + 2;
            while (j < n && isCssIdentChar(line.at(j)))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Keyword);
            i = j;
            continue;
        }
        if (c == QLatin1Char('!') && i + 1 < n && isCssIdentChar(line.at(i + 1))) {
            int j = i + 2;
            while (j < n && isCssIdentChar(line.at(j)))
                ++j;
            const QString word = line.mid(i + 1, j - i - 1).toLower();
            if (word == QStringLiteral("important")) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
                i = j;
                continue;
            }
        }
        if (c.isDigit() || (c == QLatin1Char('.') && i + 1 < n && line.at(i + 1).isDigit())) {
            int j = i;
            while (j < n && (line.at(j).isDigit() || line.at(j) == QLatin1Char('.')))
                ++j;
            if (j < n && (line.at(j) == QLatin1Char('e') || line.at(j) == QLatin1Char('E'))) {
                ++j;
                if (j < n && (line.at(j) == QLatin1Char('+') || line.at(j) == QLatin1Char('-')))
                    ++j;
                while (j < n && line.at(j).isDigit())
                    ++j;
            }
            while (j < n && (line.at(j).isLetter() || line.at(j) == QLatin1Char('%')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }
        if (isCssIdentChar(c) && !c.isDigit()) {
            int j = i + 1;
            while (j < n && isCssIdentChar(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (next < n && line.at(next) == QLatin1Char('(')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            } else if (next < n && line.at(next) == QLatin1Char(':')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            } else {
                static const QString values = QStringLiteral(
                    "none auto inherit initial unset block inline flex grid solid bold italic "
                    "transparent currentcolor relative absolute fixed sticky hidden visible");
                if (values.split(QLatin1Char(' ')).contains(word.toLower()))
                    appendToken(tokens, i, j - i, TokenKind::Keyword);
                else
                    appendToken(tokens, i, j - i, TokenKind::Tag);
            }
            i = j;
            continue;
        }
        if (QStringLiteral("{}[]():;,.#>+~*=/").contains(c)) {
            appendToken(tokens, i, 1, TokenKind::Operator);
            ++i;
            continue;
        }
        ++i;
    }
    return state;
}

bool isFenceLine(const QString &line, QChar *fenceChar, int *count)
{
    int i = 0;
    while (i < line.size() && i < 4 && line.at(i) == QLatin1Char(' '))
        ++i;
    if (i >= line.size())
        return false;
    const QChar c = line.at(i);
    if (c != QLatin1Char('`') && c != QLatin1Char('~'))
        return false;
    int run = 0;
    while (i + run < line.size() && line.at(i + run) == c)
        ++run;
    if (run < 3)
        return false;
    if (fenceChar)
        *fenceChar = c;
    if (count)
        *count = run;
    return true;
}

bool isHorizontalRule(const QString &trimmed)
{
    if (trimmed.isEmpty())
        return false;
    const QChar marker = trimmed.at(0);
    if (marker != QLatin1Char('-') && marker != QLatin1Char('*') && marker != QLatin1Char('_'))
        return false;
    int count = 0;
    for (const QChar c : trimmed) {
        if (c == marker)
            ++count;
        else if (!isSpace(c))
            return false;
    }
    return count >= 3;
}

void scanMarkdownInline(const QString &line, int i, QVector<Token> *tokens)
{
    const int n = line.size();
    while (i < n) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('`')) {
            int run = 0;
            while (i + run < n && line.at(i + run) == QLatin1Char('`'))
                ++run;
            const QString close(run, QLatin1Char('`'));
            const int end = line.indexOf(close, i + run);
            if (end >= 0) {
                appendToken(tokens, i, end + run - i, TokenKind::Code);
                i = end + run;
                continue;
            }
            appendToken(tokens, i, run, TokenKind::Markup);
            i += run;
            continue;
        }
        if (c == QLatin1Char('[') || (c == QLatin1Char('!') && i + 1 < n
                                      && line.at(i + 1) == QLatin1Char('['))) {
            const int open = c == QLatin1Char('!') ? i + 1 : i;
            const int close = line.indexOf(QLatin1Char(']'), open + 1);
            if (close >= 0 && close + 1 < n
                && (line.at(close + 1) == QLatin1Char('(') || line.at(close + 1) == QLatin1Char('['))) {
                const QChar closing = line.at(close + 1) == QLatin1Char('(') ? QLatin1Char(')')
                                                                              : QLatin1Char(']');
                const int end = line.indexOf(closing, close + 2);
                if (end >= 0) {
                    appendToken(tokens, i, end + 1 - i, TokenKind::Link);
                    i = end + 1;
                    continue;
                }
            }
            appendToken(tokens, i, 1, TokenKind::Markup);
            ++i;
            continue;
        }
        if (c == QLatin1Char('<')) {
            const QString lower = line.mid(i).toLower();
            if (lower.startsWith(QStringLiteral("<http://")) || lower.startsWith(QStringLiteral("<https://"))
                || lower.startsWith(QStringLiteral("<mailto:"))) {
                const int end = line.indexOf(QLatin1Char('>'), i + 1);
                if (end >= 0) {
                    appendToken(tokens, i, end + 1 - i, TokenKind::Link);
                    i = end + 1;
                    continue;
                }
            }
            if (i + 1 < n && (line.at(i + 1).isLetter() || line.at(i + 1) == QLatin1Char('/')
                              || line.at(i + 1) == QLatin1Char('!'))) {
                const int end = line.indexOf(QLatin1Char('>'), i + 1);
                if (end >= 0) {
                    appendToken(tokens, i, end + 1 - i, TokenKind::Tag);
                    i = end + 1;
                    continue;
                }
            }
        }
        if (c == QLatin1Char('*') || c == QLatin1Char('_') || c == QLatin1Char('~')) {
            int run = 0;
            while (i + run < n && line.at(i + run) == c)
                ++run;
            appendToken(tokens, i, run, TokenKind::Markup);
            i += run;
            continue;
        }
        if (c == QLatin1Char('\\') && i + 1 < n) {
            appendToken(tokens, i, 2, TokenKind::Markup);
            i += 2;
            continue;
        }
        ++i;
    }
}

LexerState lexMarkdownLine(const QString &line, const LexerState &inputState, QVector<Token> *tokens)
{
    LexerState state = inputState;
    const int n = line.size();

    if (state.mode == 1) {
        int leading = 0;
        while (leading < n && leading < 4 && line.at(leading) == QLatin1Char(' '))
            ++leading;
        const QChar fence = static_cast<QChar>(state.aux);
        int run = 0;
        while (leading + run < n && line.at(leading + run) == fence)
            ++run;
        bool onlyFence = run >= static_cast<int>(state.flags);
        for (int j = leading + run; onlyFence && j < n; ++j) {
            if (!isSpace(line.at(j)))
                onlyFence = false;
        }
        appendToken(tokens, 0, n, TokenKind::Code);
        if (onlyFence)
            return LexerState{};
        return state;
    }

    int leading = 0;
    while (leading < n && leading < 4 && line.at(leading) == QLatin1Char(' '))
        ++leading;
    if (leading >= n)
        return LexerState{};

    QChar fenceChar;
    int fenceCount = 0;
    if (isFenceLine(line, &fenceChar, &fenceCount)) {
        appendToken(tokens, 0, n, TokenKind::Code);
        state.mode = 1;
        state.aux = static_cast<quint8>(fenceChar.unicode() & 0xFF);
        state.flags = static_cast<quint8>(qMin(fenceCount, 255));
        return state;
    }

    if (line.at(leading) == QLatin1Char('#')) {
        int count = 0;
        while (leading + count < n && line.at(leading + count) == QLatin1Char('#'))
            ++count;
        if (count >= 1 && count <= 6
            && (leading + count == n || isSpace(line.at(leading + count)))) {
            appendToken(tokens, 0, n, TokenKind::Heading);
            return LexerState{};
        }
    }

    const QString trimmed = line.trimmed();
    if (!trimmed.isEmpty() && trimmed.count(QLatin1Char('=')) == trimmed.size()
        && trimmed.size() >= 2) {
        appendToken(tokens, 0, n, TokenKind::Heading);
        return LexerState{};
    }
    if (isHorizontalRule(trimmed)) {
        appendToken(tokens, 0, n, TokenKind::Markup);
        return LexerState{};
    }

    if (line.at(leading) == QLatin1Char('>')) {
        appendToken(tokens, 0, n, TokenKind::Quote);
        return LexerState{};
    }

    int contentStart = leading;
    if (line.at(leading) == QLatin1Char('-') || line.at(leading) == QLatin1Char('*')
        || line.at(leading) == QLatin1Char('+')) {
        if (leading + 1 < n && isSpace(line.at(leading + 1))) {
            appendToken(tokens, leading, 1, TokenKind::Markup);
            contentStart = leading + 2;
        }
    } else if (line.at(leading).isDigit()) {
        int j = leading;
        while (j < n && line.at(j).isDigit())
            ++j;
        if (j < n && (line.at(j) == QLatin1Char('.') || line.at(j) == QLatin1Char(')'))
            && j + 1 < n && isSpace(line.at(j + 1))) {
            appendToken(tokens, leading, j + 1 - leading, TokenKind::Markup);
            contentStart = j + 2;
        }
    }

    scanMarkdownInline(line, contentStart, tokens);
    return LexerState{};
}

} // namespace

namespace LexerDetail {

LexerState lexXml(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexMarkupLine(line, state, tokens, false);
}

LexerState lexHtml(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexMarkupLine(line, state, tokens, true);
}

LexerState lexCss(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexCssLine(line, state, tokens);
}

LexerState lexMarkdown(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    return lexMarkdownLine(line, state, tokens);
}

} // namespace LexerDetail
