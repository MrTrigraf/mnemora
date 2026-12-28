#include "markdownpreview.h"
#include "markdowntable.h"
#include "language.h"
#include "lexer.h"
#include "textdocument.h"
#include "../images/imageutils.h"

#include "cmark-gfm-core-extensions.h"
#include "cmark-gfm-extension_api.h"
#include "cmark-gfm.h"

#include <QHash>
#include <QRunnable>
#include <QRegularExpression>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <functional>

namespace {

struct ParseContext {
    QStringList rawLines;
    QVector<MarkdownLine> lines;
    QVector<MarkdownBlock> blocks;
    QVector<int> lineBlock;
    int lineCount = 0;
};

int addBlock(ParseContext &ctx, MarkdownBlockKind kind, int startLine, int endLine)
{
    if (ctx.lineCount <= 0)
        return -1;
    startLine = qBound(0, startLine, ctx.lineCount - 1);
    endLine = qBound(startLine, endLine, ctx.lineCount - 1);
    MarkdownBlock block;
    block.kind = kind;
    block.startLine = startLine;
    block.endLine = endLine;
    const int index = ctx.blocks.size();
    ctx.blocks.append(block);
    for (int line = startLine; line <= endLine; ++line) {
        if (ctx.lineBlock.at(line) < 0) {
            ctx.lineBlock[line] = index;
            ctx.lines[line].blockIndex = index;
        }
    }
    return index;
}

void ensureLineInBlock(ParseContext &ctx, int line, int blockIndex)
{
    if (line < 0 || line >= ctx.lineCount || blockIndex < 0)
        return;
    if (ctx.lineBlock.at(line) < 0) {
        ctx.lineBlock[line] = blockIndex;
        ctx.lines[line].blockIndex = blockIndex;
    }
}

void appendRun(ParseContext &ctx, int line, const MarkdownRun &run, QVector<MarkdownRun> *target)
{
    if (run.text.isEmpty() && run.sourceStart < 0)
        return;
    if (target) {
        target->append(run);
        return;
    }
    if (line < 0 || line >= ctx.lineCount)
        return;
    ctx.lines[line].runs.append(run);
}

int nodeStartLine0(cmark_node *node)
{
    return cmark_node_get_start_line(node) - 1;
}

int nodeEndLine0(cmark_node *node)
{
    const int start = cmark_node_get_start_line(node);
    int end = cmark_node_get_end_line(node);
    const int column = cmark_node_get_end_column(node);
    if (column == 0 && end > start)
        --end;
    return end - 1;
}

QString typeString(cmark_node *node)
{
    const char *text = cmark_node_get_type_string(node);
    return text ? QString::fromUtf8(text) : QString();
}

QString expandTabs(const QString &line)
{
    if (!line.contains(QLatin1Char('\t')))
        return line;
    QString out;
    out.reserve(line.size() + 8);
    for (const QChar c : line) {
        if (c == QLatin1Char('\t'))
            out.append(QStringLiteral("    "));
        else
            out.append(c);
    }
    return out;
}

quint64 fnv1aHash(QStringView text)
{
    quint64 hash = 1469598103934665603ULL;
    for (const QChar c : text) {
        hash ^= static_cast<quint64>(c.unicode());
        hash *= 1099511628211ULL;
    }
    return hash;
}

bool parseWikiImageSize(const QString &suffix, int *width, int *height)
{
    *width = 0;
    *height = 0;
    const QString value = suffix.trimmed();
    if (value.isEmpty())
        return true;
    const int x = value.indexOf(QLatin1Char('x'));
    const QString wPart = x >= 0 ? value.left(x) : value;
    const QString hPart = x >= 0 ? value.mid(x + 1) : QString();
    if (wPart.isEmpty() || (x >= 0 && hPart.isEmpty()))
        return false;
    for (const QChar c : wPart) {
        if (!c.isDigit())
            return false;
    }
    for (const QChar c : hPart) {
        if (!c.isDigit())
            return false;
    }
    bool okW = false, okH = true;
    const int w = wPart.toInt(&okW);
    int h = 0;
    if (x >= 0)
        h = hPart.toInt(&okH);
    if (!okW || !okH || !ImageUtils::validateDisplaySize(w, h))
        return false;
    *width = w;
    *height = h;
    return true;
}

void maskDataUriPayloads(QStringList *lines)
{
    if (!lines)
        return;
    for (QString &line : *lines) {
        if (!line.contains(QStringLiteral("data:image/"), Qt::CaseInsensitive))
            continue;
        int pos = 0;
        while (pos < line.size()) {
            const int dataAt = line.indexOf(QStringLiteral("data:image/"), pos, Qt::CaseInsensitive);
            if (dataAt < 0)
                break;
            const int comma = line.indexOf(QLatin1Char(','), dataAt);
            if (comma < 0 || comma - dataAt > 256)
                break;
            const QString header = line.mid(dataAt, comma - dataAt).toLower();
            if (!header.endsWith(QStringLiteral(";base64"))) {
                pos = comma + 1;
                continue;
            }
            int end = comma + 1;
            while (end < line.size()) {
                const QChar c = line.at(end);
                if (!(c.isLetterOrNumber() || c == QLatin1Char('+') || c == QLatin1Char('/')
                      || c == QLatin1Char('='))) {
                    break;
                }
                line[end] = QLatin1Char('A');
                ++end;
            }
            if (end == comma + 1)
                break;
            pos = end;
        }
    }
}

QString decodeEntities(const QString &text)
{
    if (!text.contains(QLatin1Char('&')))
        return text;
    QString out = text;
    out.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    out.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    out.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    out.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    out.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    out.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    out.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));

    static const QRegularExpression numericRe(QStringLiteral("&#(x?)([0-9A-Fa-f]+);"));
    QString decoded;
    decoded.reserve(out.size());
    int last = 0;
    auto it = numericRe.globalMatch(out);
    while (it.hasNext()) {
        const auto match = it.next();
        decoded.append(out.mid(last, match.capturedStart(0) - last));
        bool ok = false;
        const uint codePoint = match.captured(2).toUInt(&ok, match.captured(1) == QStringLiteral("x") ? 16 : 10);
        if (ok && codePoint > 0 && codePoint <= 0x10FFFF
            && !(codePoint >= 0xD800 && codePoint <= 0xDFFF)) {
            if (codePoint <= 0xFFFF) {
                decoded.append(QChar(static_cast<ushort>(codePoint)));
            } else {
                const char32_t codePoint32 = static_cast<char32_t>(codePoint);
                decoded.append(QString::fromUcs4(&codePoint32, 1));
            }
        } else {
            decoded.append(match.captured(0));
        }
        last = match.capturedEnd(0);
    }
    decoded.append(out.mid(last));
    return decoded;
}

struct HtmlTag {
    bool closing = false;
    bool selfClosing = false;
    QString name;
    QHash<QString, QString> attrs;
};

int findTagEnd(const QString &text, int lt)
{
    if (lt < 0 || lt >= text.size())
        return -1;
    if (text.mid(lt, 4) == QStringLiteral("<!--")) {
        const int end = text.indexOf(QStringLiteral("-->"), lt + 4);
        return end < 0 ? -1 : end + 2;
    }
    int i = lt + 1;
    QChar quote;
    while (i < text.size()) {
        const QChar c = text.at(i);
        if (!quote.isNull()) {
            if (c == quote)
                quote = QChar();
        } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            quote = c;
        } else if (c == QLatin1Char('>')) {
            return i;
        }
        ++i;
    }
    return -1;
}

bool parseHtmlTag(const QString &literal, HtmlTag *tag)
{
    QString text = literal.trimmed();
    if (text.startsWith(QLatin1Char('<')) && text.endsWith(QLatin1Char('>')))
        text = text.mid(1, text.size() - 2).trimmed();
    if (text.isEmpty() || text.startsWith(QLatin1Char('!')) || text.startsWith(QLatin1Char('?')))
        return false;
    if (text.startsWith(QLatin1Char('/'))) {
        tag->closing = true;
        text = text.mid(1).trimmed();
    }
    if (text.endsWith(QLatin1Char('/'))) {
        tag->selfClosing = true;
        text.chop(1);
        text = text.trimmed();
    }
    int i = 0;
    while (i < text.size() && (text.at(i).isLetterOrNumber() || text.at(i) == QLatin1Char('-')
                               || text.at(i) == QLatin1Char(':'))) {
        ++i;
    }
    if (i == 0)
        return false;
    tag->name = text.left(i).toLower();
    const QString rest = text.mid(i);
    static const QRegularExpression attrRe(
        QStringLiteral("([A-Za-z_:][A-Za-z0-9_:.-]*)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'>/]+))"));
    auto it = attrRe.globalMatch(rest);
    while (it.hasNext()) {
        const auto match = it.next();
        QString value = match.captured(2);
        if (match.capturedLength(2) == 0) {
            if (match.capturedLength(3) > 0)
                value = match.captured(3);
            else
                value = match.captured(4);
        }
        tag->attrs.insert(match.captured(1).toLower(), decodeEntities(value));
    }
    return true;
}

bool isDangerousTag(const QString &name)
{
    static const QSet<QString> dangerous{
        QStringLiteral("script"), QStringLiteral("style"), QStringLiteral("iframe"),
        QStringLiteral("form"), QStringLiteral("object"), QStringLiteral("embed"),
        QStringLiteral("svg"), QStringLiteral("video"), QStringLiteral("audio")
    };
    return dangerous.contains(name);
}

bool isAllowedHtmlTag(const QString &name)
{
    static const QSet<QString> allowed{
        QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("strong"),
        QStringLiteral("i"), QStringLiteral("em"), QStringLiteral("u"),
        QStringLiteral("s"), QStringLiteral("del"), QStringLiteral("code"),
        QStringLiteral("kbd"), QStringLiteral("span"), QStringLiteral("br"),
        QStringLiteral("sub"), QStringLiteral("sup"), QStringLiteral("mark"),
        QStringLiteral("div"), QStringLiteral("p"), QStringLiteral("ul"),
        QStringLiteral("ol"), QStringLiteral("li"), QStringLiteral("blockquote"),
        QStringLiteral("pre"), QStringLiteral("hr"), QStringLiteral("details"),
        QStringLiteral("summary"), QStringLiteral("center")
    };
    return allowed.contains(name);
}

QColor parseColorValue(const QString &value)
{
    const QString lower = value.trimmed().toLower();
    if (lower.startsWith(QLatin1Char('#'))) {
        const QColor c(lower);
        return c.isValid() ? c : QColor();
    }
    static const QHash<QString, QColor> named{
        {QStringLiteral("black"), QColor(Qt::black)},
        {QStringLiteral("white"), QColor(Qt::white)},
        {QStringLiteral("red"), QColor(QStringLiteral("#F7768E"))},
        {QStringLiteral("green"), QColor(QStringLiteral("#9ECE6A"))},
        {QStringLiteral("blue"), QColor(QStringLiteral("#7AA2F7"))},
        {QStringLiteral("yellow"), QColor(QStringLiteral("#E0AF68"))},
        {QStringLiteral("orange"), QColor(QStringLiteral("#FF9E64"))},
        {QStringLiteral("purple"), QColor(QStringLiteral("#BB9AF7"))},
        {QStringLiteral("gray"), QColor(QStringLiteral("#888888"))},
        {QStringLiteral("grey"), QColor(QStringLiteral("#888888"))},
        {QStringLiteral("cyan"), QColor(QStringLiteral("#7DCFFF"))},
        {QStringLiteral("magenta"), QColor(QStringLiteral("#BB9AF7"))}
    };
    return named.value(lower);
}

struct HtmlFrame {
    QString tag;
    quint32 style = 0;
    QColor color;
    QColor background;
    QString url;
    int align = -1;
};

struct HtmlState {
    QVector<HtmlFrame> frames;
    QStringList skipTags;

    quint32 style = 0;
    QColor color;
    QColor background;
    QString url;
    int align = 0;
    int listDepth = 0;
    int quoteDepth = 0;
    bool pre = false;

    bool skipping() const { return !skipTags.isEmpty(); }

    void recompute()
    {
        style = 0;
        color = QColor();
        background = QColor();
        url.clear();
        align = 0;
        listDepth = 0;
        quoteDepth = 0;
        pre = false;
        for (const HtmlFrame &frame : frames) {
            style |= frame.style;
            if (frame.color.isValid())
                color = frame.color;
            if (frame.background.isValid())
                background = frame.background;
            if (!frame.url.isEmpty())
                url = frame.url;
            if (frame.align >= 0)
                align = frame.align;
            if (frame.tag == QStringLiteral("ul") || frame.tag == QStringLiteral("ol"))
                ++listDepth;
            if (frame.tag == QStringLiteral("blockquote"))
                ++quoteDepth;
            if (frame.tag == QStringLiteral("pre"))
                pre = true;
        }
    }
};

void applyStyleAttribute(const QString &style, HtmlFrame *frame)
{
    const QStringList declarations = style.split(QLatin1Char(';'));
    for (const QString &declaration : declarations) {
        const int colon = declaration.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        const QString property = declaration.left(colon).trimmed().toLower();
        const QString value = declaration.mid(colon + 1).trimmed().toLower();
        if (property == QStringLiteral("color")) {
            const QColor c = parseColorValue(value);
            if (c.isValid())
                frame->color = c;
        } else if (property == QStringLiteral("background-color")) {
            const QColor c = parseColorValue(value);
            if (c.isValid())
                frame->background = c;
        } else if (property == QStringLiteral("font-weight")) {
            if (value == QStringLiteral("bold") || value == QStringLiteral("bolder")
                || value.toInt() >= 600)
                frame->style |= MdStyleBold;
        } else if (property == QStringLiteral("font-style")) {
            if (value == QStringLiteral("italic") || value == QStringLiteral("oblique"))
                frame->style |= MdStyleItalic;
        } else if (property == QStringLiteral("text-decoration")
                   || property == QStringLiteral("text-decoration-line")) {
            if (value.contains(QStringLiteral("underline")))
                frame->style |= MdStyleUnderline;
            if (value.contains(QStringLiteral("line-through")))
                frame->style |= MdStyleStrike;
        } else if (property == QStringLiteral("text-align")) {
            if (value == QStringLiteral("center"))
                frame->align = 1;
            else if (value == QStringLiteral("right"))
                frame->align = 2;
            else if (value == QStringLiteral("left"))
                frame->align = 0;
        }
    }
}

// 0 = ordinary tag, 1 = <br>, 2 = <hr>.
int applyHtmlTag(const QString &literal, HtmlState &state)
{
    constexpr int MaxHtmlNesting = 64;
    HtmlTag tag;
    if (!parseHtmlTag(literal, &tag))
        return 0;

    if (state.skipping()) {
        if (tag.closing) {
            if (tag.name == state.skipTags.constLast())
                state.skipTags.removeLast();
        } else if (isDangerousTag(tag.name) && !tag.selfClosing
                   && state.skipTags.size() < MaxHtmlNesting) {
            state.skipTags.append(tag.name);
        }
        return 0;
    }

    if (tag.name == QStringLiteral("br") && !tag.closing)
        return 1;
    if (tag.name == QStringLiteral("hr") && !tag.closing)
        return 2;

    if (isDangerousTag(tag.name)) {
        if (!tag.closing && !tag.selfClosing && state.skipTags.size() < MaxHtmlNesting)
            state.skipTags.append(tag.name);
        return 0;
    }

    if (tag.closing) {
        for (int i = state.frames.size() - 1; i >= 0; --i) {
            if (state.frames.at(i).tag == tag.name) {
                state.frames.resize(i);
                break;
            }
        }
        state.recompute();
        return 0;
    }

    if (!isAllowedHtmlTag(tag.name))
        return 0;

    HtmlFrame frame;
    frame.tag = tag.name;
    if (tag.name == QStringLiteral("b") || tag.name == QStringLiteral("strong"))
        frame.style |= MdStyleBold;
    else if (tag.name == QStringLiteral("i") || tag.name == QStringLiteral("em"))
        frame.style |= MdStyleItalic;
    else if (tag.name == QStringLiteral("u"))
        frame.style |= MdStyleUnderline;
    else if (tag.name == QStringLiteral("s") || tag.name == QStringLiteral("del"))
        frame.style |= MdStyleStrike;
    else if (tag.name == QStringLiteral("code") || tag.name == QStringLiteral("kbd")
             || tag.name == QStringLiteral("pre"))
        frame.style |= MdStyleCode;
    else if (tag.name == QStringLiteral("mark"))
        frame.style |= MdStyleMark;
    else if (tag.name == QStringLiteral("sub"))
        frame.style |= MdStyleSub;
    else if (tag.name == QStringLiteral("sup"))
        frame.style |= MdStyleSup;
    else if (tag.name == QStringLiteral("summary"))
        frame.style |= MdStyleBold;
    else if (tag.name == QStringLiteral("center"))
        frame.align = 1;
    else if (tag.name == QStringLiteral("a")) {
        const QString href = tag.attrs.value(QStringLiteral("href")).trimmed();
        const QString lower = href.toLower();
        const bool safe = lower.startsWith(QStringLiteral("http://"))
                          || lower.startsWith(QStringLiteral("https://"))
                          || lower.startsWith(QStringLiteral("mailto:"));
        if (!href.isEmpty() && safe) {
            frame.style |= MdStyleLink | MdStyleUnderline;
            frame.url = href;
        }
    }

    const QString alignAttr = tag.attrs.value(QStringLiteral("align")).trimmed().toLower();
    if (alignAttr == QStringLiteral("center"))
        frame.align = 1;
    else if (alignAttr == QStringLiteral("right"))
        frame.align = 2;
    else if (alignAttr == QStringLiteral("left"))
        frame.align = 0;

    const QString style = tag.attrs.value(QStringLiteral("style"));
    if (!style.isEmpty())
        applyStyleAttribute(style, &frame);

    if (!tag.selfClosing && state.frames.size() < MaxHtmlNesting) {
        state.frames.append(frame);
        state.recompute();
    }
    return 0;
}

bool hasExcessiveBlockquoteNesting(const QStringList &lines)
{
    constexpr int MaxBlockquoteDepth = 64;
    bool inFence = false;
    QChar fenceChar;
    int fenceLength = 0;
    for (const QString &raw : lines) {
        const int n = raw.size();
        int lead = 0;
        while (lead < n && lead < 3 && raw.at(lead) == QLatin1Char(' '))
            ++lead;
        if (lead < n && (raw.at(lead) == QLatin1Char('`') || raw.at(lead) == QLatin1Char('~'))) {
            const QChar c = raw.at(lead);
            int run = 0;
            int pos = lead;
            while (pos < n && raw.at(pos) == c) {
                ++run;
                ++pos;
            }
            if (run >= 3) {
                if (!inFence) {
                    inFence = true;
                    fenceChar = c;
                    fenceLength = run;
                } else if (c == fenceChar && run >= fenceLength
                           && raw.mid(pos).trimmed().isEmpty()) {
                    inFence = false;
                }
                continue;
            }
        }
        if (inFence)
            continue;
        int depth = 0;
        int pos = 0;
        while (pos < n) {
            int spaces = 0;
            while (pos < n && raw.at(pos) == QLatin1Char(' ') && spaces < 3) {
                ++pos;
                ++spaces;
            }
            if (pos < n && raw.at(pos) == QLatin1Char('>')) {
                ++depth;
                ++pos;
                if (pos < n && (raw.at(pos) == QLatin1Char(' ') || raw.at(pos) == QLatin1Char('\t')))
                    ++pos;
                continue;
            }
            break;
        }
        if (depth > MaxBlockquoteDepth)
            return true;
    }
    return false;
}

void appendStyledText(ParseContext &ctx, int line, const QString &text, int sourceBase,
                      quint32 baseStyle, int baseColor, const QString &baseUrl,
                      const HtmlState &html, QVector<MarkdownRun> *target)
{
    if (text.isEmpty() || html.skipping())
        return;

    const quint32 style = baseStyle | html.style;
    const QColor customColor = html.color.isValid() ? html.color : QColor();
    const QColor background = html.background;
    const QString url = !html.url.isEmpty() ? html.url : baseUrl;

    auto emitPlain = [&](const QString &part, int offset) {
        if (part.isEmpty())
            return;
        MarkdownRun run;
        run.text = part;
        run.style = style;
        run.color = baseColor;
        if (customColor.isValid())
            run.customColor = customColor;
        else if ((style & MdStyleLink) && run.color == MdColorDefault)
            run.color = MdColorBlue;
        run.background = background;
        run.url = url;
        if (sourceBase >= 0) {
            run.sourceStart = sourceBase + offset;
            run.sourceEnd = sourceBase + offset + part.size();
        }
        appendRun(ctx, line, run, target);
    };

    int cursor = 0;
    if (!text.contains(QLatin1Char('[')) && !text.contains(QLatin1Char('#'))) {
        emitPlain(text, 0);
        return;
    }

    static const QRegularExpression specialRe(
        QStringLiteral("(!?\\[\\[[^\\]\\n]+\\]\\]|!\\[[^\\]\\n]*\\]\\([^\\)\\n]*\\)|(?<![A-Za-z0-9_/])#[A-Za-z0-9_][A-Za-z0-9_/-]*)"));
    auto it = specialRe.globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        const int start = match.capturedStart(0);
        const int end = match.capturedEnd(0);
        if (start > cursor)
            emitPlain(text.mid(cursor, start - cursor), cursor);

        const QString token = match.captured(0);
        MarkdownRun run;
        run.sourceStart = sourceBase >= 0 ? sourceBase + start : -1;
        run.sourceEnd = sourceBase >= 0 ? sourceBase + end : -1;
        run.style = style;
        run.color = baseColor;
        if (customColor.isValid())
            run.customColor = customColor;
        run.background = background;
        run.url = url;
        if (token.startsWith(QStringLiteral("![["))) {
            QString inner = token.mid(3, token.size() - 5);
            const int pipe = inner.indexOf(QLatin1Char('|'));
            const QString rawTarget = (pipe >= 0 ? inner.left(pipe) : inner).trimmed();
            const QString suffix = pipe >= 0 ? inner.mid(pipe + 1).trimmed() : QString();
            QString display = pipe >= 0 ? inner.mid(pipe + 1) : inner;
            const int hash = display.indexOf(QLatin1Char('#'));
            if (hash > 0 && pipe < 0)
                display = display.left(hash);
            const bool wikiImage = !rawTarget.isEmpty()
                                   && !rawTarget.contains(QLatin1Char('#'))
                                   && ImageUtils::isImageName(rawTarget);
            if (wikiImage) {
                run.imageKind = MarkdownImageKind::Wiki;
                run.imageTarget = rawTarget;
                run.url = rawTarget;
                int imageWidth = 0;
                int imageHeight = 0;
                const bool parsedSize = parseWikiImageSize(suffix, &imageWidth, &imageHeight);
                if (suffix.isEmpty()) {
                    run.imageWidth = 0;
                    run.imageHeight = 0;
                } else if (parsedSize) {
                    run.imageWidth = imageWidth;
                    run.imageHeight = imageHeight;
                    run.imageTitle = suffix;
                } else {
                    const bool looksNumeric = suffix.contains(QRegularExpression(
                        QStringLiteral("^[0-9]+(?:[xX][0-9]+)?$")));
                    if (looksNumeric) {
                        run.imageError = QStringLiteral("image.error.invalid_size");
                    } else {
                        run.imageTitle = suffix;
                    }
                }
                const int slash = rawTarget.lastIndexOf(QLatin1Char('/'));
                run.text = slash < 0 ? rawTarget : rawTarget.mid(slash + 1);
                if (run.text.isEmpty())
                    run.text = QStringLiteral("image");
                run.style |= MdStyleImage;
                run.color = MdColorSecondary;
                run.customColor = QColor();
            } else {
                if (display.trimmed().isEmpty())
                    display = inner;
                run.text = display.trimmed();
                run.url = rawTarget;
                run.style |= MdStyleEmbed | MdStyleMuted;
                run.color = MdColorSecondary;
                run.customColor = QColor();
            }
        } else if (token.startsWith(QStringLiteral("!["))) {
            const int closeBracket = token.indexOf(QStringLiteral("]("));
            QString alt = closeBracket > 0 ? token.mid(2, closeBracket - 2).trimmed() : QString();
            if (alt.isEmpty())
                alt = QStringLiteral("image");
            const QString inside = closeBracket > 0
                ? token.mid(closeBracket + 2, token.size() - closeBracket - 3).trimmed()
                : QString();
            QString dest;
            QString title;
            QString rest = inside;
            if (rest.startsWith(QLatin1Char('<'))) {
                const int gt = rest.indexOf(QLatin1Char('>'));
                if (gt > 1) {
                    dest = rest.mid(1, gt - 1).trimmed();
                    rest = rest.mid(gt + 1).trimmed();
                }
            } else {
                int space = 0;
                while (space < rest.size() && !rest.at(space).isSpace())
                    ++space;
                dest = rest.left(space).trimmed();
                rest = rest.mid(space).trimmed();
            }
            if (rest.size() >= 2
                && ((rest.startsWith(QLatin1Char('"')) && rest.endsWith(QLatin1Char('"')))
                    || (rest.startsWith(QLatin1Char('\'')) && rest.endsWith(QLatin1Char('\''))))) {
                title = rest.mid(1, rest.size() - 2);
            }
            run.text = alt;
            run.style = style | MdStyleImage;
            run.color = MdColorSecondary;
            run.background = background;
            run.customColor = QColor();
            run.imageTitle = title;
            int width = 0;
            int height = 0;
            bool sizeTitle = false;
            if (ImageUtils::parseTitleDisplaySize(title, &width, &height, &sizeTitle)) {
                run.imageWidth = width;
                run.imageHeight = height;
            }
            run.imageKind = MarkdownImageKind::Markdown;
            if (dest.isEmpty() || dest.contains(QChar(0)) || dest.size() > 4096
                || dest.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive)) {
                run.imageTarget.clear();
                run.imageError = QStringLiteral("image.error.invalid");
            } else {
                run.imageTarget = dest;
                run.url = dest;
            }
        } else if (token.startsWith(QStringLiteral("[["))) {
            QString inner = token.mid(2, token.size() - 4);
            const int pipe = inner.indexOf(QLatin1Char('|'));
            const QString rawTarget = (pipe >= 0 ? inner.left(pipe) : inner).trimmed();
            QString targetName = rawTarget;
            const int hash = targetName.indexOf(QLatin1Char('#'));
            if (hash > 0)
                targetName = targetName.left(hash);
            QString display = pipe >= 0 ? inner.mid(pipe + 1) : rawTarget;
            if (display.trimmed().isEmpty())
                display = rawTarget;
            run.text = display.trimmed();
            run.url = rawTarget;
            run.style |= MdStyleWiki | MdStyleLink;
            if (!customColor.isValid())
                run.color = MdColorBlue;
            run.customColor = QColor();
        } else {
            run.text = token;
            run.style |= MdStyleTag;
            if (!customColor.isValid())
                run.color = MdColorAccent;
            run.customColor = QColor();
        }
        if (!run.text.isEmpty())
            appendRun(ctx, line, run, target);
        cursor = end;
    }
    if (cursor < text.size())
        emitPlain(text.mid(cursor), cursor);
}

void processInlineChildren(ParseContext &ctx, cmark_node *node, HtmlState &html,
                           quint32 style, int color, const QString &url,
                           QVector<MarkdownRun> *target, int depth = 0);

QString collectPlainText(cmark_node *node, int depth = 0)
{
    if (depth > 128)
        return {};
    QString out;
    for (cmark_node *child = cmark_node_first_child(node); child; child = cmark_node_next(child)) {
        const cmark_node_type type = cmark_node_get_type(child);
        if (type == CMARK_NODE_TEXT || type == CMARK_NODE_CODE) {
            const char *lit = cmark_node_get_literal(child);
            if (lit)
                out.append(QString::fromUtf8(lit));
        } else if (type == CMARK_NODE_SOFTBREAK || type == CMARK_NODE_LINEBREAK) {
            out.append(QLatin1Char(' '));
        } else if (type != CMARK_NODE_HTML_INLINE) {
            out.append(collectPlainText(child, depth + 1));
        }
    }
    return out;
}

void processInlineChildren(ParseContext &ctx, cmark_node *node, HtmlState &html,
                           quint32 style, int color, const QString &url,
                           QVector<MarkdownRun> *target, int depth)
{
    if (depth > 128)
        return;
    for (cmark_node *child = cmark_node_first_child(node); child; child = cmark_node_next(child)) {
        const QString ts = typeString(child);
        if (ts == QStringLiteral("strikethrough")) {
            processInlineChildren(ctx, child, html, style | MdStyleStrike, color, url, target,
                                  depth + 1);
            continue;
        }
        const cmark_node_type type = cmark_node_get_type(child);
        const int line = nodeStartLine0(child);
        if (!target && html.align != 0 && line >= 0 && line < ctx.lineCount)
            ctx.lines[line].align = html.align;
        const int startColumn = cmark_node_get_start_column(child) - 1;
        const int endColumn = cmark_node_get_end_column(child);
        switch (type) {
        case CMARK_NODE_TEXT: {
            const char *lit = cmark_node_get_literal(child);
            if (!lit)
                break;
            const QString text = QString::fromUtf8(lit);
            appendStyledText(ctx, line, text, startColumn >= 0 ? startColumn : -1,
                             style, color, url, html, target);
            break;
        }
        case CMARK_NODE_SOFTBREAK:
        case CMARK_NODE_LINEBREAK:
            break;
        case CMARK_NODE_EMPH:
            processInlineChildren(ctx, child, html, style | MdStyleItalic, color, url, target,
                                  depth + 1);
            break;
        case CMARK_NODE_STRONG:
            processInlineChildren(ctx, child, html, style | MdStyleBold, color, url, target,
                                  depth + 1);
            break;
        case CMARK_NODE_LINK: {
            const char *linkUrl = cmark_node_get_url(child);
            const QString urlText = linkUrl ? QString::fromUtf8(linkUrl) : QString();
            processInlineChildren(ctx, child, html, style | MdStyleLink | MdStyleUnderline,
                                  color == MdColorDefault ? MdColorBlue : color, urlText, target,
                                  depth + 1);
            break;
        }
        case CMARK_NODE_IMAGE: {
            if (html.skipping())
                break;
            QString alt = collectPlainText(child).trimmed();
            if (alt.isEmpty())
                alt = QStringLiteral("image");
            MarkdownRun run;
            run.text = alt;
            run.style = style | html.style | MdStyleImage;
            run.color = MdColorSecondary;
            run.sourceStart = startColumn >= 0 ? startColumn : -1;
            run.sourceEnd = endColumn;
            run.background = html.background;
            const char *urlPtr = cmark_node_get_url(child);
            const char *titlePtr = cmark_node_get_title(child);
            const QString title = titlePtr ? QString::fromUtf8(titlePtr) : QString();
            run.imageTitle = title;
            int width = 0;
            int height = 0;
            bool sizeTitle = false;
            if (ImageUtils::parseTitleDisplaySize(title, &width, &height, &sizeTitle)) {
                run.imageWidth = width;
                run.imageHeight = height;
            }
            const bool isDataUri = urlPtr && qstrncmp(urlPtr, "data:", 5) == 0;
            if (isDataUri) {
                run.imageKind = MarkdownImageKind::DataUri;
                const QString rawLine = ctx.rawLines.value(line);
                const int searchFrom = qMax(0, startColumn);
                const int dataAt = rawLine.indexOf(QStringLiteral("data:"), searchFrom,
                                                   Qt::CaseInsensitive);
                const int comma = dataAt >= 0 ? rawLine.indexOf(QLatin1Char(','), dataAt) : -1;
                const int semi = dataAt >= 0 ? rawLine.indexOf(QLatin1Char(';'), dataAt) : -1;
                if (dataAt >= 0 && comma > dataAt && semi > dataAt && semi < comma
                    && rawLine.mid(semi, comma - semi).compare(QStringLiteral(";base64"),
                                                              Qt::CaseInsensitive) == 0) {
                    run.imageMime = rawLine.mid(dataAt + 5, semi - dataAt - 5).toLower();
                    int payloadEnd = comma + 1;
                    while (payloadEnd < rawLine.size()) {
                        const QChar c = rawLine.at(payloadEnd);
                        if (!(c.isLetterOrNumber() || c == QLatin1Char('+') || c == QLatin1Char('/')
                              || c == QLatin1Char('=')))
                            break;
                        ++payloadEnd;
                    }
                    run.imageDataColumn = dataAt;
                    run.imageDataLength = payloadEnd - dataAt;
                    run.imageDataHash = fnv1aHash(QStringView(rawLine).mid(dataAt, payloadEnd - dataAt));
                } else {
                    run.imageError = QStringLiteral("image.error.invalid");
                }
            } else {
                run.imageKind = MarkdownImageKind::Markdown;
                run.imageTarget = urlPtr ? QString::fromUtf8(urlPtr) : QString();
                if (run.imageTarget.size() > 4096) {
                    run.imageTarget.clear();
                    run.imageError = QStringLiteral("image.error.invalid");
                } else {
                    run.url = run.imageTarget;
                }
            }
            appendRun(ctx, line, run, target);
            break;
        }
        case CMARK_NODE_CODE: {
            if (html.skipping())
                break;
            const char *lit = cmark_node_get_literal(child);
            if (!lit)
                break;
            QString text = QString::fromUtf8(lit);
            text.replace(QLatin1Char('\n'), QLatin1Char(' '));
            MarkdownRun run;
            run.text = text;
            run.style = style | html.style | MdStyleCode;
            run.color = color;
            if (html.color.isValid())
                run.customColor = html.color;
            run.background = html.background;
            run.url = !html.url.isEmpty() ? html.url : url;
            run.sourceStart = startColumn >= 0 ? startColumn : -1;
            run.sourceEnd = endColumn;
            appendRun(ctx, line, run, target);
            break;
        }
        case CMARK_NODE_HTML_INLINE: {
            const char *lit = cmark_node_get_literal(child);
            if (!lit)
                break;
            const int effect = applyHtmlTag(QString::fromUtf8(lit), html);
            if (effect == 1 && !html.skipping()) {
                MarkdownRun run;
                run.text = QStringLiteral(" ");
                run.style = style | html.style;
                run.color = MdColorDefault;
                appendRun(ctx, line, run, target);
            }
            break;
        }
        default:
            processInlineChildren(ctx, child, html, style, color, url, target, depth + 1);
            break;
        }
    }
}

int calloutColorRole(const QString &type)
{
    const QString t = type.toLower();
    if (t == QStringLiteral("note") || t == QStringLiteral("info")
        || t == QStringLiteral("abstract") || t == QStringLiteral("summary")
        || t == QStringLiteral("tldr") || t == QStringLiteral("quote")
        || t == QStringLiteral("cite"))
        return MdColorBlue;
    if (t == QStringLiteral("tip") || t == QStringLiteral("hint")
        || t == QStringLiteral("success") || t == QStringLiteral("check")
        || t == QStringLiteral("example"))
        return MdColorGreen;
    if (t == QStringLiteral("question") || t == QStringLiteral("help")
        || t == QStringLiteral("faq") || t == QStringLiteral("todo"))
        return MdColorCyan;
    if (t == QStringLiteral("warning") || t == QStringLiteral("caution")
        || t == QStringLiteral("attention"))
        return MdColorYellow;
    if (t == QStringLiteral("danger") || t == QStringLiteral("error")
        || t == QStringLiteral("failure") || t == QStringLiteral("fail")
        || t == QStringLiteral("missing") || t == QStringLiteral("bug"))
        return MdColorRed;
    return MdColorAccent;
}

QString capitalizeFirst(const QString &text)
{
    if (text.isEmpty())
        return text;
    return text.left(1).toUpper() + text.mid(1);
}

void processList(ParseContext &ctx, cmark_node *list, int depth, int quoteDepth,
                 int forcedBlockIndex, bool ordered);

void processQuoteChildren(ParseContext &ctx, cmark_node *node, int blockIndex,
                          int quoteDepth)
{
    if (quoteDepth > 64)
        return;
    for (cmark_node *child = cmark_node_first_child(node); child; child = cmark_node_next(child)) {
        const cmark_node_type type = cmark_node_get_type(child);
        if (type == CMARK_NODE_PARAGRAPH || type == CMARK_NODE_HEADING) {
            const int start = nodeStartLine0(child);
            const int end = nodeEndLine0(child);
            for (int line = start; line <= end; ++line)
                ensureLineInBlock(ctx, line, blockIndex);
            if (type == CMARK_NODE_HEADING && start >= 0 && start < ctx.lineCount)
                ctx.lines[start].headingLevel = cmark_node_get_heading_level(child);
            HtmlState html;
            processInlineChildren(ctx, child, html, 0, MdColorDefault, QString(), nullptr);
        } else if (type == CMARK_NODE_BLOCK_QUOTE) {
            processQuoteChildren(ctx, child, blockIndex, quoteDepth + 1);
        } else if (type == CMARK_NODE_LIST) {
            processList(ctx, child, 0, quoteDepth + 1, blockIndex, false);
        } else if (type == CMARK_NODE_CODE_BLOCK) {
            const int start = nodeStartLine0(child);
            const int end = nodeEndLine0(child);
            for (int line = start; line <= end; ++line) {
                ensureLineInBlock(ctx, line, blockIndex);
                if (line >= 0 && line < ctx.lineCount) {
                    MarkdownRun run;
                    run.text = expandTabs(ctx.rawLines.value(line));
                    run.style = MdStyleCode;
                    run.color = MdColorSecondary;
                    ctx.lines[line].runs.append(run);
                }
            }
        } else if (type == CMARK_NODE_THEMATIC_BREAK) {
            const int line = nodeStartLine0(child);
            ensureLineInBlock(ctx, line, blockIndex);
            if (line >= 0 && line < ctx.lineCount)
                ctx.lines[line].horizontalRule = true;
        } else if (cmark_node_first_child(child)) {
            processQuoteChildren(ctx, child, blockIndex, quoteDepth);
        }
    }
}

void processCodeBlock(ParseContext &ctx, cmark_node *node)
{
    const int start = nodeStartLine0(node);
    const int end = nodeEndLine0(node);
    const int bi = addBlock(ctx, MarkdownBlockKind::CodeBlock, start, end);
    if (bi < 0)
        return;
    const char *info = cmark_node_get_fence_info(node);
    const QString infoText = info ? QString::fromUtf8(info).trimmed() : QString();
    MarkdownBlock &block = ctx.blocks[bi];
    block.codeLanguage = infoText.section(QLatin1Char(' '), 0, 0).trimmed().toLower();

    const QString startRaw = ctx.rawLines.value(start).trimmed();
    const QString endRaw = ctx.rawLines.value(end).trimmed();
    const bool fenceStart = startRaw.startsWith(QStringLiteral("```"))
                            || startRaw.startsWith(QStringLiteral("~~~"));
    const bool fenceEnd = endRaw.startsWith(QStringLiteral("```"))
                          || endRaw.startsWith(QStringLiteral("~~~"));
    block.codeFenced = fenceStart;
    int firstCode = start;
    int lastCode = end;
    if (fenceStart) {
        firstCode = start + 1;
        lastCode = fenceEnd && end > start ? end - 1 : end;
    }
    block.codeStartLine = firstCode;
    block.codeEndLine = lastCode;

    auto setFenceLine = [&](int line, bool showLanguage) {
        if (line < 0 || line >= ctx.lineCount)
            return;
        MarkdownLine &ld = ctx.lines[line];
        ld.indentChars = 1;
        ld.runs.clear();
        const LanguageId fenceLanguage = LanguageRegistry::fromName(block.codeLanguage);
        if (showLanguage && !block.codeLanguage.isEmpty()) {
            MarkdownRun run;
            run.text = fenceLanguage != LanguageId::Plain
                           ? LanguageRegistry::displayName(fenceLanguage)
                           : block.codeLanguage;
            run.style = MdStyleMuted;
            run.color = MdColorSecondary;
            ld.runs.append(run);
        }
    };

    if (fenceStart)
        setFenceLine(start, true);
    if (fenceEnd && end > start)
        setFenceLine(end, false);

    const LanguageId language = LanguageRegistry::fromName(block.codeLanguage);
    LexerState state;
    for (int line = firstCode; line <= lastCode; ++line) {
        if (line < 0 || line >= ctx.lineCount)
            continue;
        const QString raw = ctx.rawLines.value(line);
        const QString display = expandTabs(raw);
        MarkdownLine &ld = ctx.lines[line];
        ld.indentChars = 1;
        ld.runs.clear();
        QVector<Token> tokens;
        if (language != LanguageId::Plain)
            state = lexLine(language, display, state, &tokens);
        if (tokens.isEmpty()) {
            if (!display.isEmpty()) {
                MarkdownRun run;
                run.text = display;
                run.sourceStart = 0;
                run.sourceEnd = raw.size();
                ld.runs.append(run);
            }
            continue;
        }
        int cursor = 0;
        auto appendPlain = [&](int start, int length) {
            if (length <= 0)
                return;
            MarkdownRun run;
            run.text = display.mid(start, length);
            run.sourceStart = start;
            run.sourceEnd = start + length;
            ld.runs.append(run);
        };
        for (const Token &token : tokens) {
            const int tokenStart = qBound(0, token.start, static_cast<int>(display.size()));
            const int tokenEnd = qBound(tokenStart, token.start + token.length,
                                        static_cast<int>(display.size()));
            if (tokenStart > cursor)
                appendPlain(cursor, tokenStart - cursor);
            const QString part = display.mid(tokenStart, tokenEnd - tokenStart);
            if (!part.isEmpty()) {
                MarkdownRun run;
                run.text = part;
                run.tokenKind = static_cast<int>(token.kind);
                run.sourceStart = tokenStart;
                run.sourceEnd = tokenEnd;
                ld.runs.append(run);
            }
            cursor = qMax(cursor, tokenEnd);
        }
        if (cursor < display.size())
            appendPlain(cursor, display.size() - cursor);
    }
}

void processTable(ParseContext &ctx, cmark_node *table)
{
    const int start = nodeStartLine0(table);
    const int end = nodeEndLine0(table);
    const int bi = addBlock(ctx, MarkdownBlockKind::Table, start, end);
    if (bi < 0)
        return;
    MarkdownBlock &block = ctx.blocks[bi];
    const int columns = qMax(1, static_cast<int>(cmark_gfm_extensions_get_table_columns(table)));
    block.tableAligns.resize(columns);
    block.tableWidths.fill(0, columns);
    const uint8_t *alignments = cmark_gfm_extensions_get_table_alignments(table);
    for (int c = 0; c < columns; ++c) {
        const char a = alignments ? static_cast<char>(alignments[c]) : 'l';
        block.tableAligns[c] = a == QLatin1Char('c') ? 1 : a == QLatin1Char('r') ? 2 : 0;
    }

    for (cmark_node *row = cmark_node_first_child(table); row; row = cmark_node_next(row)) {
        const QString rowType = typeString(row);
        if (rowType != QStringLiteral("table_header") && rowType != QStringLiteral("table_row"))
            continue;
        const int rowLine = nodeStartLine0(row);
        if (rowLine < 0 || rowLine >= ctx.lineCount)
            continue;
        MarkdownLine &ld = ctx.lines[rowLine];
        ensureLineInBlock(ctx, rowLine, bi);
        ld.tableHeader = rowType == QStringLiteral("table_header");
        ld.tableCells.clear();
        ld.runs.clear();
        const QString rawRow = ctx.rawLines.value(rowLine);
        const QVector<QPair<int, int>> cellRanges = tableCellContentRanges(rawRow);
        int col = 0;
        for (cmark_node *cell = cmark_node_first_child(row); cell; cell = cmark_node_next(cell)) {
            QVector<MarkdownRun> cellRuns;
            HtmlState html;
            processInlineChildren(ctx, cell, html, 0, MdColorDefault, QString(), &cellRuns);
            if (col < cellRanges.size()) {
                const int rangeStart = cellRanges.at(col).first;
                const int rangeEnd = cellRanges.at(col).second;
                int searchFrom = rangeStart;
                for (MarkdownRun &run : cellRuns) {
                    if (run.text.isEmpty())
                        continue;
                    int found = rawRow.indexOf(run.text, searchFrom);
                    if (found < 0 || found + run.text.size() > rangeEnd)
                        found = rawRow.indexOf(run.text, rangeStart);
                    if (found >= rangeStart && found + run.text.size() <= rangeEnd) {
                        run.sourceStart = found;
                        run.sourceEnd = found + run.text.size();
                        searchFrom = run.sourceEnd;
                    } else {
                        run.sourceStart = rangeStart;
                        run.sourceEnd = rangeStart + qMin(run.text.size(), rangeEnd - rangeStart);
                    }
                }
            }
            int width = 0;
            for (const MarkdownRun &run : cellRuns)
                width += run.text.size();
            if (col < columns) {
                block.tableWidths[col] = qMax(block.tableWidths[col], width);
            }
            ld.tableCells.append(cellRuns);
            ++col;
        }
        while (ld.tableCells.size() < columns)
            ld.tableCells.append(QVector<MarkdownRun>());
        const int separatorLine = rowLine + 1;
        if (ld.tableHeader && separatorLine <= end && separatorLine < ctx.lineCount
            && looksLikeTableSeparator(ctx.rawLines.value(separatorLine))) {
            ensureLineInBlock(ctx, separatorLine, bi);
            ctx.lines[separatorLine].tableSeparator = true;
            ctx.lines[separatorLine].runs.clear();
            ctx.lines[separatorLine].tableCells.clear();
        }
    }
}

void emitHtmlText(ParseContext &ctx, int line, const QString &text, int startColumn,
                  const HtmlState &state)
{
    if (text.isEmpty() || state.skipping())
        return;
    appendStyledText(ctx, line, decodeEntities(text), startColumn, 0, MdColorDefault,
                     QString(), state, nullptr);
}

void processHtmlBlock(ParseContext &ctx, cmark_node *node)
{
    const int start = nodeStartLine0(node);
    int end = nodeEndLine0(node);
    const char *literal = cmark_node_get_literal(node);
    if (literal) {
        const QByteArray raw(literal);
        int newlines = raw.count('\n');
        const int literalLines = raw.endsWith('\n') ? qMax(1, newlines) : qMax(1, newlines + 1);
        const int fromLiteral = start + literalLines - 1;
        if (end < start || fromLiteral > end)
            end = fromLiteral;
    }
    end = qBound(start, end, ctx.lineCount - 1);
    const int bi = addBlock(ctx, MarkdownBlockKind::HtmlBlock, start, end);
    if (bi < 0)
        return;
    HtmlState state;
    for (int line = start; line <= end; ++line) {
        if (line < 0 || line >= ctx.lineCount)
            continue;
        ensureLineInBlock(ctx, line, bi);
        const QString raw = ctx.rawLines.value(line);
        int lineAlign = 0;
        int i = 0;
        while (i < raw.size()) {
            const int lt = raw.indexOf(QLatin1Char('<'), i);
            if (lt < 0) {
                emitHtmlText(ctx, line, raw.mid(i), i, state);
                break;
            }
            if (lt > i)
                emitHtmlText(ctx, line, raw.mid(i, lt - i), i, state);
            const int gt = findTagEnd(raw, lt);
            if (gt < 0) {
                emitHtmlText(ctx, line, raw.mid(lt), lt, state);
                break;
            }
            const QString tagStr = raw.mid(lt, gt - lt + 1);
            HtmlTag tag;
            if (parseHtmlTag(tagStr, &tag)) {
                if (!state.skipping() && tag.name == QStringLiteral("hr") && !tag.closing) {
                    ctx.lines[line].horizontalRule = true;
                } else if (!state.skipping() && tag.name == QStringLiteral("li") && !tag.closing) {
                    MarkdownRun marker;
                    marker.text = QStringLiteral("\u2022 ");
                    marker.style = MdStyleMuted;
                    marker.color = MdColorSecondary;
                    ctx.lines[line].runs.append(marker);
                    applyHtmlTag(tagStr, state);
                } else if (tag.name == QStringLiteral("br") && !tag.closing) {
                    if (!state.skipping()) {
                        MarkdownRun space;
                        space.text = QStringLiteral(" ");
                        space.style = state.style;
                        space.color = MdColorDefault;
                        appendRun(ctx, line, space, nullptr);
                    }
                } else if (tag.name == QStringLiteral("li") && tag.closing) {
                    if (!state.skipping()) {
                        applyHtmlTag(tagStr, state);
                        MarkdownRun space;
                        space.text = QStringLiteral(" ");
                        space.style = state.style;
                        space.color = MdColorDefault;
                        appendRun(ctx, line, space, nullptr);
                    }
                } else {
                    applyHtmlTag(tagStr, state);
                }
                if (state.align != 0)
                    lineAlign = state.align;
            }
            i = gt + 1;
        }
        MarkdownLine &ld = ctx.lines[line];
        if (ld.indentChars == 0)
            ld.indentChars = state.quoteDepth * 2 + state.listDepth * 2;
        ld.align = lineAlign != 0 ? lineAlign : state.align;
    }
}

void processBlockQuote(ParseContext &ctx, cmark_node *node, int quoteDepth)
{
    const int start = nodeStartLine0(node);
    const int end = nodeEndLine0(node);
    QString calloutType;
    QString calloutTitle;
    const QString firstRaw = ctx.rawLines.value(start);
    static const QRegularExpression calloutRe(
        QStringLiteral("^\\s{0,3}>\\s*\\[!([A-Za-z][A-Za-z0-9_-]*)\\][+-]?(?:\\s+(.*))?\\s*$"));
    const auto match = calloutRe.match(firstRaw);
    const bool callout = match.hasMatch();
    if (callout) {
        calloutType = match.captured(1).toLower();
        calloutTitle = match.captured(2).trimmed();
        if (calloutTitle.isEmpty())
            calloutTitle = capitalizeFirst(calloutType);
    }

    const int bi = addBlock(ctx, callout ? MarkdownBlockKind::Callout : MarkdownBlockKind::BlockQuote,
                            start, end);
    if (bi < 0)
        return;
    MarkdownBlock &block = ctx.blocks[bi];
    block.quoteDepth = quoteDepth;
    if (callout) {
        block.calloutType = calloutType;
        block.calloutTitle = calloutTitle;
        block.calloutColor = calloutColorRole(calloutType);
    }

    processQuoteChildren(ctx, node, bi, quoteDepth);

    if (callout) {
        if (start >= 0 && start < ctx.lineCount) {
            MarkdownLine &first = ctx.lines[start];
            first.runs.clear();
            MarkdownRun title;
            title.text = calloutTitle;
            title.style = MdStyleBold | MdStyleCalloutTitle;
            title.color = block.calloutColor;
            title.sourceStart = -1;
            first.runs.append(title);
        }
    }

    for (int line = start; line <= end; ++line) {
        if (line < 0 || line >= ctx.lineCount)
            continue;
        MarkdownLine &ld = ctx.lines[line];
        ld.indentChars = qMax(ld.indentChars, quoteDepth * 2);
        if (!callout) {
            for (MarkdownRun &run : ld.runs) {
                if (run.color == MdColorDefault
                    && !(run.style & (MdStyleLink | MdStyleCode | MdStyleWiki | MdStyleTag | MdStyleImage))) {
                    run.color = MdColorSecondary;
                    run.style |= MdStyleMuted;
                }
            }
        }
    }
}

void processList(ParseContext &ctx, cmark_node *list, int depth, int quoteDepth,
                 int forcedBlockIndex, bool orderedOverride)
{
    if (depth > 64 || quoteDepth > 64)
        return;
    const bool ordered = orderedOverride
                         || cmark_node_get_list_type(list) == CMARK_ORDERED_LIST;
    static const QRegularExpression markerRe(
        QStringLiteral("^(\\s*)([-*+]|\\d+[.)])(\\s+)"));
    static const QRegularExpression taskRe(QStringLiteral("^\\[([ xX])\\]"));

    for (cmark_node *item = cmark_node_first_child(list); item; item = cmark_node_next(item)) {
        const int itemStart = nodeStartLine0(item);
        int itemEnd = nodeEndLine0(item);
        if (itemEnd < itemStart)
            itemEnd = itemStart;
        if (itemStart < 0 || itemStart >= ctx.lineCount)
            continue;
        itemEnd = qBound(itemStart, itemEnd, ctx.lineCount - 1);

        const int bi = forcedBlockIndex >= 0 ? forcedBlockIndex
                                             : addBlock(ctx, MarkdownBlockKind::ListItem,
                                                        itemStart, itemEnd);
        if (bi < 0)
            continue;
        if (forcedBlockIndex >= 0) {
            for (int l = itemStart; l <= itemEnd; ++l)
                ensureLineInBlock(ctx, l, bi);
        }

        MarkdownBlock &block = ctx.blocks[bi];
        const int baseIndent = depth * 2 + quoteDepth * 2;
        const QString rawStart = ctx.rawLines.value(itemStart);
        const auto markerMatch = markerRe.match(rawStart);
        int contentStart = markerMatch.hasMatch() ? markerMatch.capturedEnd(0)
                                                  : static_cast<int>(rawStart.size() - rawStart.trimmed().size());
        bool task = false;
        bool checked = false;
        int checkboxColumn = -1;
        QString markerText;
        bool markerFound = false;
        if (markerMatch.hasMatch()) {
            markerFound = true;
            const QString token = markerMatch.captured(2);
            const auto taskMatch = taskRe.match(rawStart.mid(contentStart));
            if (taskMatch.hasMatch()) {
                task = true;
                checked = taskMatch.captured(1) != QStringLiteral(" ");
                checkboxColumn = contentStart + taskMatch.capturedStart(0);
            } else if (ordered) {
                QString number = token;
                if (number.endsWith(QLatin1Char(')')))
                    number = number.left(number.size() - 1) + QLatin1Char('.');
                markerText = number + QStringLiteral(" ");
                if (forcedBlockIndex < 0)
                    block.listNumber = token.left(token.size() - 1).toInt();
            } else {
                static const QStringList bullets{QStringLiteral("\u2022"), QStringLiteral("\u25e6"),
                                                 QStringLiteral("\u25aa")};
                markerText = bullets.at(depth % bullets.size()) + QStringLiteral(" ");
            }
        }
        const int continuationIndent = baseIndent + (task ? 3 : qMax(2, markerText.size()));
        if (forcedBlockIndex < 0) {
            block.listDepth = depth;
            block.listOrdered = ordered;
        }

        MarkdownLine &first = ctx.lines[itemStart];
        ensureLineInBlock(ctx, itemStart, bi);
        first.indentChars = baseIndent;
        if (task) {
            first.task = true;
            first.taskChecked = checked;
            first.checkboxColumn = checkboxColumn;
        } else if (markerFound && !markerText.isEmpty()) {
            MarkdownRun marker;
            marker.text = markerText;
            marker.style = MdStyleMuted;
            marker.color = MdColorSecondary;
            marker.sourceStart = -1;
            first.runs.prepend(marker);
        }

        for (cmark_node *child = cmark_node_first_child(item); child;
             child = cmark_node_next(child)) {
            const cmark_node_type type = cmark_node_get_type(child);
            if (type == CMARK_NODE_PARAGRAPH || type == CMARK_NODE_HEADING) {
                const int pStart = nodeStartLine0(child);
                const int pEnd = nodeEndLine0(child);
                for (int l = pStart; l <= pEnd; ++l)
                    ensureLineInBlock(ctx, l, bi);
                if (type == CMARK_NODE_HEADING && pStart >= 0 && pStart < ctx.lineCount)
                    ctx.lines[pStart].headingLevel = cmark_node_get_heading_level(child);
                HtmlState html;
                processInlineChildren(ctx, child, html, 0, MdColorDefault, QString(), nullptr);
                for (int l = qMax(pStart, itemStart + 1); l <= pEnd; ++l) {
                    if (l < 0 || l >= ctx.lineCount)
                        continue;
                    if (ctx.lines[l].indentChars == 0)
                        ctx.lines[l].indentChars = continuationIndent;
                }
            } else if (type == CMARK_NODE_LIST) {
                processList(ctx, child, depth + 1, quoteDepth, bi, false);
            } else if (type == CMARK_NODE_CODE_BLOCK) {
                const int cStart = nodeStartLine0(child);
                const int cEnd = nodeEndLine0(child);
                for (int l = cStart; l <= cEnd; ++l) {
                    ensureLineInBlock(ctx, l, bi);
                    if (l < 0 || l >= ctx.lineCount)
                        continue;
                    MarkdownRun run;
                    run.text = expandTabs(ctx.rawLines.value(l));
                    run.style = MdStyleCode;
                    ctx.lines[l].runs.append(run);
                    if (ctx.lines[l].indentChars == 0)
                        ctx.lines[l].indentChars = continuationIndent;
                }
            } else if (cmark_node_first_child(child)) {
                processQuoteChildren(ctx, child, bi, quoteDepth);
            }
        }
    }
}

void processBlock(ParseContext &ctx, cmark_node *node)
{
    const cmark_node_type type = cmark_node_get_type(node);
    const QString ts = typeString(node);
    if (ts == QStringLiteral("table")) {
        processTable(ctx, node);
        return;
    }
    switch (type) {
    case CMARK_NODE_DOCUMENT:
        for (cmark_node *child = cmark_node_first_child(node); child;
             child = cmark_node_next(child))
            processBlock(ctx, child);
        break;
    case CMARK_NODE_HEADING: {
        const int start = nodeStartLine0(node);
        const int end = nodeEndLine0(node);
        const int bi = addBlock(ctx, MarkdownBlockKind::Heading, start, end);
        if (bi < 0)
            break;
        const int level = cmark_node_get_heading_level(node);
        ctx.blocks[bi].headingLevel = level;
        if (start >= 0 && start < ctx.lineCount)
            ctx.lines[start].headingLevel = level;
        HtmlState html;
        processInlineChildren(ctx, node, html, 0, MdColorDefault, QString(), nullptr);
        break;
    }
    case CMARK_NODE_PARAGRAPH: {
        const int start = nodeStartLine0(node);
        const int end = nodeEndLine0(node);
        addBlock(ctx, MarkdownBlockKind::Paragraph, start, end);
        HtmlState html;
        processInlineChildren(ctx, node, html, 0, MdColorDefault, QString(), nullptr);
        break;
    }
    case CMARK_NODE_CODE_BLOCK:
        processCodeBlock(ctx, node);
        break;
    case CMARK_NODE_HTML_BLOCK:
        processHtmlBlock(ctx, node);
        break;
    case CMARK_NODE_THEMATIC_BREAK: {
        const int line = nodeStartLine0(node);
        addBlock(ctx, MarkdownBlockKind::ThematicBreak, line, line);
        if (line >= 0 && line < ctx.lineCount)
            ctx.lines[line].horizontalRule = true;
        break;
    }
    case CMARK_NODE_BLOCK_QUOTE:
        processBlockQuote(ctx, node, 1);
        break;
    case CMARK_NODE_LIST:
        processList(ctx, node, 0, 0, -1, false);
        break;
    default:
        for (cmark_node *child = cmark_node_first_child(node); child;
             child = cmark_node_next(child)) {
            if (cmark_node_get_type(child) & CMARK_NODE_TYPE_BLOCK)
                processBlock(ctx, child);
        }
        break;
    }
}

bool frontmatterLineValid(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return true;
    if (trimmed.startsWith(QStringLiteral("- ")))
        return true;
    if (raw.startsWith(QLatin1Char(' ')) || raw.startsWith(QLatin1Char('\t')))
        return true;
    return raw.contains(QLatin1Char(':'));
}

void fillFrontmatterRuns(ParseContext &ctx, int start, int end)
{
    for (int line = start + 1; line < end; ++line) {
        const QString raw = ctx.rawLines.value(line);
        const QString trimmed = raw.trimmed();
        MarkdownLine &ld = ctx.lines[line];
        ld.indentChars = 1;
        if (trimmed.isEmpty())
            continue;
        if (trimmed.startsWith(QStringLiteral("- "))) {
            MarkdownRun bullet;
            bullet.text = QStringLiteral("\u2022 ");
            bullet.style = MdStyleMuted;
            bullet.color = MdColorSecondary;
            ld.runs.append(bullet);
            MarkdownRun value;
            value.text = trimmed.mid(2);
            value.sourceStart = raw.indexOf(trimmed);
            value.sourceEnd = raw.size();
            ld.runs.append(value);
            continue;
        }
        const int colon = raw.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            const QString key = raw.left(colon).trimmed();
            const QString value = raw.mid(colon + 1).trimmed();
            MarkdownRun keyRun;
            keyRun.text = key;
            keyRun.style = MdStyleMuted;
            keyRun.color = MdColorSecondary;
            keyRun.sourceStart = raw.indexOf(key);
            keyRun.sourceEnd = keyRun.sourceStart + key.size();
            ld.runs.append(keyRun);
            MarkdownRun sep;
            sep.text = QStringLiteral(": ");
            sep.style = MdStyleMuted;
            sep.color = MdColorSecondary;
            ld.runs.append(sep);
            MarkdownRun valueRun;
            valueRun.text = value;
            valueRun.sourceStart = raw.indexOf(value, colon + 1);
            valueRun.sourceEnd = raw.size();
            ld.runs.append(valueRun);
        } else {
            MarkdownRun run;
            run.text = trimmed;
            run.style = MdStyleMuted;
            run.color = MdColorSecondary;
            run.sourceStart = raw.indexOf(trimmed);
            run.sourceEnd = raw.size();
            ld.runs.append(run);
        }
    }
}

QString unquoteYamlScalar(QString value)
{
    value = value.trimmed();
    if (value.size() >= 2
        && ((value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            || (value.startsWith(QLatin1Char('\'')) && value.endsWith(QLatin1Char('\''))))) {
        value = value.mid(1, value.size() - 2);
    }
    return value;
}

void parseFrontmatterProperties(const QStringList &rawLines, int start, int end,
                                MarkdownBlock &block)
{
    block.frontmatterProperties.clear();
    for (int i = start; i < end; ++i) {
        const QString raw = rawLines.value(i);
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty())
            continue;
        if (trimmed.startsWith(QStringLiteral("- ")) || trimmed == QStringLiteral("-")) {
            if (!block.frontmatterProperties.isEmpty()) {
                MarkdownProperty &prop = block.frontmatterProperties.last();
                const QString item = trimmed.mid(2).trimmed();
                if (!item.isEmpty())
                    prop.listValues.append(unquoteYamlScalar(item));
                prop.itemLines.append(i);
                prop.isList = true;
            }
            continue;
        }
        const int colon = raw.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        MarkdownProperty prop;
        prop.key = raw.left(colon).trimmed();
        prop.keyLine = i;
        const QString value = raw.mid(colon + 1).trimmed();
        if (value.startsWith(QLatin1Char('[')) && value.endsWith(QLatin1Char(']'))) {
            const QStringList items = value.mid(1, value.size() - 2)
                                          .split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString &item : items) {
                const QString cleaned = unquoteYamlScalar(item);
                if (!cleaned.isEmpty())
                    prop.listValues.append(cleaned);
            }
            prop.isList = true;
        } else if (value.isEmpty()) {
            prop.isList = true;
        } else {
            prop.value = unquoteYamlScalar(value);
        }
        block.frontmatterProperties.append(prop);
    }
}

void parseDocument(ParseContext &ctx)
{
    ctx.lines.resize(ctx.lineCount);
    ctx.lineBlock.fill(-1, ctx.lineCount);
    if (ctx.lineCount == 0)
        return;

    QStringList bodyLines = ctx.rawLines;
    int frontmatterEnd = -1;
    bool frontmatterValid = true;
    if (ctx.rawLines.value(0).trimmed() == QStringLiteral("---")) {
        for (int i = 1; i < ctx.lineCount; ++i) {
            if (ctx.rawLines.value(i).trimmed() == QStringLiteral("---")) {
                frontmatterEnd = i;
                break;
            }
        }
        if (frontmatterEnd > 0) {
            for (int i = 1; i < frontmatterEnd; ++i) {
                if (!frontmatterLineValid(ctx.rawLines.value(i))) {
                    frontmatterValid = false;
                    break;
                }
            }
            const int bi = addBlock(ctx, MarkdownBlockKind::Frontmatter, 0, frontmatterEnd);
            if (bi >= 0) {
                ctx.blocks[bi].alwaysRaw = !frontmatterValid;
                if (frontmatterValid) {
                    fillFrontmatterRuns(ctx, 0, frontmatterEnd);
                    parseFrontmatterProperties(ctx.rawLines, 1, frontmatterEnd, ctx.blocks[bi]);
                }
            }
            for (int i = 0; i <= frontmatterEnd; ++i)
                bodyLines[i].clear();
        } else {
            int unclosedEnd = 0;
            for (int i = 1; i < ctx.lineCount; ++i) {
                const QString raw = ctx.rawLines.value(i);
                if (raw.trimmed().isEmpty())
                    break;
                if (frontmatterLineValid(raw))
                    unclosedEnd = i;
                else
                    break;
            }
            if (unclosedEnd > 0) {
                const int bi = addBlock(ctx, MarkdownBlockKind::Frontmatter, 0, unclosedEnd);
                if (bi >= 0)
                    ctx.blocks[bi].alwaysRaw = true;
                for (int i = 0; i <= unclosedEnd; ++i)
                    bodyLines[i].clear();
            }
        }
    }

    maskDataUriPayloads(&bodyLines);
    if (hasExcessiveBlockquoteNesting(bodyLines))
        return;
    cmark_gfm_core_extensions_ensure_registered();
    cmark_parser *parser = cmark_parser_new(CMARK_OPT_DEFAULT);
    if (!parser)
        return;
    const char *extensions[] = {"table", "strikethrough", "autolink", "tagfilter", "tasklist"};
    for (const char *name : extensions) {
        cmark_syntax_extension *extension = cmark_find_syntax_extension(name);
        if (extension)
            cmark_parser_attach_syntax_extension(parser, extension);
    }
    const QByteArray body = bodyLines.join(QLatin1Char('\n')).toUtf8();
    cmark_parser_feed(parser, body.constData(), static_cast<size_t>(body.size()));
    cmark_node *document = cmark_parser_finish(parser);
    if (document) {
        for (cmark_node *child = cmark_node_first_child(document); child;
             child = cmark_node_next(child))
            processBlock(ctx, child);
        cmark_node_free(document);
    }
    cmark_parser_free(parser);
}

} // namespace

struct MarkdownPreview::AsyncResult {
    QVector<MarkdownLine> lines;
    QVector<MarkdownBlock> blocks;
    QVector<int> lineBlock;
};

namespace {

class ParseRunnable : public QRunnable {
public:
    explicit ParseRunnable(std::function<void()> function)
        : m_function(std::move(function))
    {
    }
    void run() override
    {
        m_function();
    }

private:
    std::function<void()> m_function;
};

} // namespace

const MarkdownLine MarkdownPreview::s_emptyLine;
const MarkdownBlock MarkdownPreview::s_emptyBlock;

MarkdownPreview::~MarkdownPreview()
{
    if (m_asyncRunning)
        QThreadPool::globalInstance()->waitForDone();
}

MarkdownPreview::MarkdownPreview(QObject *parent)
    : QObject(parent)
{
    cmark_gfm_core_extensions_ensure_registered();
    m_asyncTimer.setSingleShot(true);
    connect(&m_asyncTimer, &QTimer::timeout, this, [this] {
        if (!m_active || !m_document)
            return;
        if (m_asyncRunning) {
            m_asyncPending = true;
            return;
        }
        startAsyncParse();
    });
}

void MarkdownPreview::setDocument(TextDocument *document)
{
    if (m_document == document)
        return;
    if (m_document)
        disconnect(m_document, nullptr, this, nullptr);
    ++m_generation;
    m_asyncTimer.stop();
    m_dirty = false;
    m_asyncPending = false;
    m_document = document;
    m_parsed = false;
    m_lines.clear();
    m_blocks.clear();
    m_lineBlock.clear();
    if (m_document) {
        connect(m_document, &TextDocument::contentChanged, this, [this] {
            if (!m_active)
                return;
            markDirty();
        });
        connect(m_document, &TextDocument::documentReset, this, [this] {
            if (!m_active) {
                m_parsed = false;
                emit changed();
                return;
            }
            ++m_generation;
            m_dirty = true;
            m_asyncTimer.stop();
            m_lines.clear();
            m_blocks.clear();
            m_lineBlock.clear();
            m_parsed = false;
            emit changed();
            if (largeDocument()) {
                scheduleAsyncParse(0);
            } else {
                parse();
            }
        });
        connect(m_document, &TextDocument::metadataChanged, this, [this] {
            if (m_active && m_dirty)
                emit changed();
        });
    }
    emit changed();
}

void MarkdownPreview::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    ++m_generation;
    m_asyncTimer.stop();
    m_asyncPending = false;
    if (active) {
        m_dirty = true;
        if (largeDocument()) {
            emit changed();
            scheduleAsyncParse(0);
        } else {
            parse();
        }
    } else {
        m_dirty = false;
        m_parsed = false;
        emit changed();
    }
}

bool MarkdownPreview::largeDocument() const
{
    return m_document && m_document->length() > 32 * 1024;
}

void MarkdownPreview::markDirty()
{
    ++m_generation;
    m_dirty = true;
    if (largeDocument()) {
        scheduleAsyncParse(120);
    } else {
        m_parsed = false;
        emit changed();
    }
}

void MarkdownPreview::scheduleAsyncParse(int delayMs)
{
    if (!m_active || !m_document)
        return;
    if (m_asyncRunning) {
        m_asyncPending = true;
        return;
    }
    m_asyncPending = false;
    // Coalesce parse requests while the single-shot timer is already pending. Restarting an
    // active zero-delay QTimer leaves stale timer registrations that spin the event loop.
    if (m_asyncTimer.isActive())
        return;
    m_asyncTimer.start(delayMs);
}

void MarkdownPreview::startAsyncParse()
{
    if (!m_active || !m_document)
        return;
    m_asyncTimer.stop();
    m_asyncPending = false;
    QStringList lines;
    lines.reserve(m_document->lineCount());
    for (int i = 0; i < m_document->lineCount(); ++i)
        lines.append(m_document->lineText(i));
    const int generation = ++m_generation;
    m_asyncRunning = true;
    QPointer<MarkdownPreview> guard(this);
    auto task = [guard, generation, lines]() {
        auto context = std::make_shared<ParseContext>();
        context->lineCount = lines.size();
        context->rawLines = lines;
        parseDocument(*context);
        auto result = std::make_shared<AsyncResult>();
        result->lines = std::move(context->lines);
        result->blocks = std::move(context->blocks);
        result->lineBlock = std::move(context->lineBlock);
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(),
                                  [guard, generation, result]() {
                                      if (guard)
                                          guard->applyAsyncResult(generation, result);
                                  },
                                  Qt::QueuedConnection);
    };
    QThreadPool::globalInstance()->start(new ParseRunnable(std::move(task)));
}

void MarkdownPreview::applyAsyncResult(int generation, std::shared_ptr<AsyncResult> result)
{
    m_asyncRunning = false;
    const bool pending = m_asyncPending;
    m_asyncPending = false;
    if (generation == m_generation && m_active) {
        m_lines = std::move(result->lines);
        m_blocks = std::move(result->blocks);
        m_lineBlock = std::move(result->lineBlock);
        m_parsed = true;
        m_dirty = false;
        emit changed();
    } else if (m_active && (m_dirty || pending)) {
        scheduleAsyncParse(120);
    }
}

void MarkdownPreview::parse()
{
    if (!m_document)
        return;
    ++m_generation;
    m_asyncTimer.stop();
    m_asyncPending = false;
    ParseContext ctx;
    ctx.lineCount = m_document->lineCount();
    ctx.rawLines.reserve(ctx.lineCount);
    for (int i = 0; i < ctx.lineCount; ++i)
        ctx.rawLines.append(m_document->lineText(i));
    parseDocument(ctx);
    m_lines = std::move(ctx.lines);
    m_blocks = std::move(ctx.blocks);
    m_lineBlock = std::move(ctx.lineBlock);
    m_parsed = true;
    m_dirty = false;
    emit changed();
}

void MarkdownPreview::ensureParsed()
{
    if (!m_active || !m_document)
        return;
    if (largeDocument()) {
        if (!m_dirty)
            return;
        if (!m_asyncRunning && !m_asyncTimer.isActive() && !m_asyncPending)
            scheduleAsyncParse(0);
        return;
    }
    if (!m_parsed)
        parse();
}

const MarkdownLine &MarkdownPreview::line(int index) const
{
    if (index < 0 || index >= m_lines.size())
        return s_emptyLine;
    return m_lines.at(index);
}

const MarkdownBlock &MarkdownPreview::block(int index) const
{
    if (index < 0 || index >= m_blocks.size())
        return s_emptyBlock;
    return m_blocks.at(index);
}

int MarkdownPreview::blockForLine(int lineIndex) const
{
    if (lineIndex < 0 || lineIndex >= m_lineBlock.size())
        return -1;
    return m_lineBlock.at(lineIndex);
}

QSet<int> MarkdownPreview::activeBlocks(int cursorLine, int selectionMinLine,
                                        int selectionMaxLine, bool hasSelection) const
{
    QSet<int> active;
    const int cursorBlock = blockForLine(cursorLine);
    if (cursorBlock >= 0) {
        const MarkdownBlock &block = m_blocks.at(cursorBlock);
        const bool frontmatterSeparator = block.kind == MarkdownBlockKind::Frontmatter
                                          && (cursorLine == block.startLine
                                              || cursorLine == block.endLine);
        if (!frontmatterSeparator)
            active.insert(cursorBlock);
    }
    if (hasSelection) {
        for (int i = 0; i < m_blocks.size(); ++i) {
            const MarkdownBlock &b = m_blocks.at(i);
            if (b.startLine <= selectionMaxLine && b.endLine >= selectionMinLine)
                active.insert(i);
        }
    }
    return active;
}

int MarkdownPreview::taskToggleColumn(int lineIndex, bool *checked) const
{
    if (lineIndex < 0 || lineIndex >= m_lines.size())
        return -1;
    const MarkdownLine &l = m_lines.at(lineIndex);
    if (!l.task || l.checkboxColumn < 0)
        return -1;
    if (checked)
        *checked = l.taskChecked;
    return l.checkboxColumn + 1;
}
