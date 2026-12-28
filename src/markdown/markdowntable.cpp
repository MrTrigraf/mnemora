#include "markdowntable.h"

#include <QRegularExpression>
#include <QtGlobal>

namespace {

struct CellSpan {
    int start = 0;
    int end = 0;
};

bool isEscapedPipe(const QString &raw, int index)
{
    int backslashes = 0;
    for (int i = index - 1; i >= 0 && raw.at(i) == QLatin1Char('\\'); --i)
        ++backslashes;
    return backslashes % 2 != 0;
}

bool parseTableRow(const QString &raw, MarkdownTableRow *row, QVector<CellSpan> *spans)
{
    if (!row)
        return false;
    *row = MarkdownTableRow();
    if (spans)
        spans->clear();

    const int n = raw.size();
    int first = 0;
    while (first < n && raw.at(first).isSpace())
        ++first;
    int last = n;
    while (last > first && raw.at(last - 1).isSpace())
        --last;
    row->prefix = raw.left(first);
    row->suffix = raw.mid(last);
    if (first >= last)
        return true;

    QVector<int> pipes;
    for (int i = first; i < last; ++i) {
        if (raw.at(i) == QLatin1Char('|') && !isEscapedPipe(raw, i))
            pipes.append(i);
    }
    row->hasPipe = !pipes.isEmpty();
    if (pipes.isEmpty()) {
        row->cells.append(MarkdownTableCell{raw.mid(first, last - first)});
        if (spans)
            spans->append(CellSpan{first, last});
        return true;
    }

    const bool leading = pipes.first() == first;
    const bool trailing = pipes.last() == last - 1;
    row->leadingPipe = leading;
    row->trailingPipe = trailing;

    int segmentStart = leading ? first + 1 : first;
    bool trailingHandled = false;
    for (int pi = 0; pi < pipes.size(); ++pi) {
        if (leading && pi == 0)
            continue;
        const int pipe = pipes.at(pi);
        const bool isTrailing = trailing && pi == pipes.size() - 1;
        row->cells.append(MarkdownTableCell{raw.mid(segmentStart, pipe - segmentStart)});
        if (spans)
            spans->append(CellSpan{segmentStart, pipe});
        segmentStart = pipe + 1;
        if (isTrailing) {
            trailingHandled = true;
            break;
        }
    }
    if (!trailingHandled && !trailing && segmentStart <= last) {
        row->cells.append(MarkdownTableCell{raw.mid(segmentStart, last - segmentStart)});
        if (spans)
            spans->append(CellSpan{segmentStart, last});
    }
    return true;
}

bool isValidSeparatorCell(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^:?-+:?$"));
    return re.match(text).hasMatch();
}

bool isValidSeparatorRow(const MarkdownTableRow &row)
{
    if (row.cells.isEmpty())
        return false;
    for (const MarkdownTableCell &cell : row.cells) {
        if (!isValidSeparatorCell(cell.text()))
            return false;
    }
    return true;
}

int leadingIndent(const QString &raw)
{
    int spaces = 0;
    for (int i = 0; i < raw.size(); ++i) {
        const QChar c = raw.at(i);
        if (c == QLatin1Char(' '))
            ++spaces;
        else if (c == QLatin1Char('\t'))
            return 4;
        else
            break;
    }
    return spaces;
}

bool isBlankLine(const QString &raw)
{
    return raw.trimmed().isEmpty();
}

bool fenceRun(const QString &raw, QChar *fenceChar, int *fenceLength)
{
    if (leadingIndent(raw) > 3)
        return false;
    int pos = 0;
    while (pos < raw.size() && raw.at(pos) == QLatin1Char(' '))
        ++pos;
    if (pos >= raw.size())
        return false;
    const QChar c = raw.at(pos);
    if (c != QLatin1Char('`') && c != QLatin1Char('~'))
        return false;
    int len = 0;
    while (pos < raw.size() && raw.at(pos) == c) {
        ++len;
        ++pos;
    }
    if (len < 3)
        return false;
    if (fenceChar)
        *fenceChar = c;
    if (fenceLength)
        *fenceLength = len;
    return true;
}

bool isFenceClose(const QString &raw, QChar fenceChar, int fenceLength)
{
    if (leadingIndent(raw) > 3)
        return false;
    int pos = 0;
    while (pos < raw.size() && raw.at(pos) == QLatin1Char(' '))
        ++pos;
    if (pos >= raw.size() || raw.at(pos) != fenceChar)
        return false;
    int len = 0;
    while (pos < raw.size() && raw.at(pos) == fenceChar) {
        ++len;
        ++pos;
    }
    if (len < fenceLength)
        return false;
    return raw.mid(pos).trimmed().isEmpty();
}

bool isAtxHeading(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("^\\s{0,3}#{1,6}(?:\\s|$)"));
    return re.match(raw).hasMatch();
}

bool isBlockquoteLine(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("^\\s{0,3}>"));
    return re.match(raw).hasMatch();
}

bool isListItemLine(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("^\\s{0,3}(?:[-+*]|\\d{1,9}[.)])\\s+"));
    return re.match(raw).hasMatch();
}

bool isThematicBreak(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("^\\s{0,3}(?:\\*\\s*){3,}$|^\\s{0,3}(?:-\\s*){3,}$|^\\s{0,3}(?:_\\s*){3,}$"));
    return re.match(raw).hasMatch();
}

bool lineStartsBlock(const QString &raw)
{
    return isBlankLine(raw) || isAtxHeading(raw) || isBlockquoteLine(raw)
           || isListItemLine(raw) || isThematicBreak(raw);
}

bool frontmatterLineLooksValid(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return true;
    if (trimmed.startsWith(QLatin1Char('#')))
        return true;
    if (trimmed.startsWith(QLatin1Char('-')) || raw.startsWith(QLatin1Char(' '))
        || raw.startsWith(QLatin1Char('\t'))) {
        return true;
    }
    const int colon = trimmed.indexOf(QLatin1Char(':'));
    return colon > 0;
}

bool rawRowHasPipe(const QString &raw)
{
    for (int i = 0; i < raw.size(); ++i) {
        if (raw.at(i) == QLatin1Char('|') && !isEscapedPipe(raw, i))
            return true;
    }
    return false;
}

MarkdownTableRow makeEmptyRow(const MarkdownTable &table, int columns)
{
    MarkdownTableRow row;
    row.prefix = table.header.prefix;
    row.suffix = table.header.suffix;
    row.leadingPipe = table.header.leadingPipe;
    row.trailingPipe = table.header.trailingPipe;
    row.hasPipe = true;
    for (int c = 0; c < columns; ++c)
        row.cells.append(MarkdownTableCell{QStringLiteral("  ")});
    return row;
}

void ensureCellCount(MarkdownTableRow *row, int count)
{
    if (!row)
        return;
    while (row->cells.size() < count)
        row->cells.append(MarkdownTableCell{QStringLiteral("  ")});
}

void insertCell(MarkdownTableRow *row, int column, const QString &raw)
{
    if (!row)
        return;
    if (column < 0)
        column = 0;
    if (column > row->cells.size())
        ensureCellCount(row, column);
    row->cells.insert(column, MarkdownTableCell{raw});
}

void removeCell(MarkdownTableRow *row, int column)
{
    if (!row || column < 0 || column >= row->cells.size())
        return;
    row->cells.removeAt(column);
}

} // namespace

QString MarkdownTableRow::serialize() const
{
    QString out = prefix;
    if (leadingPipe)
        out += QLatin1Char('|');
    for (int i = 0; i < cells.size(); ++i) {
        if (i > 0)
            out += QLatin1Char('|');
        out += cells.at(i).raw;
    }
    if (trailingPipe)
        out += QLatin1Char('|');
    out += suffix;
    return out;
}

QStringList MarkdownTable::serializeLines() const
{
    QStringList lines;
    lines.reserve(rows.size() + 2);
    lines.append(header.serialize());
    lines.append(separator.serialize());
    for (const MarkdownTableRow &row : rows)
        lines.append(row.serialize());
    return lines;
}

QStringList MarkdownTable::formattedLines() const
{
    const int cols = columns();
    if (cols <= 0)
        return {};
    QVector<int> widths(cols, 3);
    const auto considerRow = [&](const MarkdownTableRow &row) {
        for (int c = 0; c < cols && c < row.cells.size(); ++c)
            widths[c] = qMax(widths.at(c), static_cast<int>(row.cells.at(c).text().size()));
    };
    considerRow(header);
    for (const MarkdownTableRow &row : rows)
        considerRow(row);

    const auto formatRow = [&](const MarkdownTableRow &row) {
        QString line = QStringLiteral("|");
        for (int c = 0; c < cols; ++c) {
            const QString text = c < row.cells.size() ? row.cells.at(c).text() : QString();
            const int padding = qMax(0, widths.at(c) - static_cast<int>(text.size()));
            const int left = padding / 2;
            const int right = padding - left;
            line += QLatin1Char(' ') + QString(left, QLatin1Char(' ')) + text
                    + QString(right, QLatin1Char(' ')) + QStringLiteral(" |");
        }
        return line;
    };

    QStringList lines;
    lines.reserve(rows.size() + 2);
    lines.append(formatRow(header));
    QString separatorLine = QStringLiteral("|");
    for (int c = 0; c < cols; ++c) {
        separatorLine += QLatin1Char(':') + QString(widths.at(c), QLatin1Char('-'))
                         + QLatin1Char(':') + QLatin1Char('|');
    }
    lines.append(separatorLine);
    for (const MarkdownTableRow &row : rows)
        lines.append(formatRow(row));
    return lines;
}

QStringList MarkdownTable::formattedEmpty(int columns, int rows)
{
    MarkdownTable table;
    table.startLine = 0;
    table.endLine = rows + 1;
    for (int c = 0; c < columns; ++c) {
        table.header.cells.append(MarkdownTableCell());
        table.separator.cells.append(MarkdownTableCell{QStringLiteral(":---:")});
    }
    table.header.hasPipe = true;
    table.header.leadingPipe = true;
    table.header.trailingPipe = true;
    table.separator.hasPipe = true;
    table.separator.leadingPipe = true;
    table.separator.trailingPipe = true;
    for (int r = 0; r < rows; ++r) {
        MarkdownTableRow row;
        row.hasPipe = true;
        row.leadingPipe = true;
        row.trailingPipe = true;
        for (int c = 0; c < columns; ++c)
            row.cells.append(MarkdownTableCell());
        table.rows.append(row);
    }
    return table.formattedLines();
}

bool looksLikeTableSeparator(const QString &raw)
{
    static const QRegularExpression re(QStringLiteral("^\\s*\\|?\\s*:?-{1,}:?\\s*(\\|\\s*:?-{1,}:?\\s*)*\\|?\\s*$"));
    return re.match(raw).hasMatch();
}

QVector<QPair<int, int>> tableCellContentRanges(const QString &raw)
{
    MarkdownTableRow row;
    QVector<CellSpan> spans;
    parseTableRow(raw, &row, &spans);
    QVector<QPair<int, int>> ranges;
    ranges.reserve(spans.size());
    for (const CellSpan &span : spans) {
        int start = span.start;
        int end = span.end;
        while (start < end && (raw.at(start) == QLatin1Char(' ') || raw.at(start) == QLatin1Char('\t')))
            ++start;
        while (end > start && (raw.at(end - 1) == QLatin1Char(' ') || raw.at(end - 1) == QLatin1Char('\t')))
            --end;
        ranges.append(qMakePair(start, end));
    }
    return ranges;
}

int markdownTableCellColumnAt(const QString &raw, int position)
{
    MarkdownTableRow row;
    QVector<CellSpan> spans;
    parseTableRow(raw, &row, &spans);
    if (spans.isEmpty())
        return 0;
    position = qBound(0, position, static_cast<int>(raw.size()));
    for (int i = 0; i < spans.size(); ++i) {
        if (position <= spans.at(i).end)
            return i;
    }
    return spans.size() - 1;
}

int markdownTableCellCaretOffset(const QString &raw, int column)
{
    MarkdownTableRow row;
    QVector<CellSpan> spans;
    parseTableRow(raw, &row, &spans);
    if (spans.isEmpty())
        return 0;
    column = qBound(0, column, spans.size() - 1);
    const CellSpan span = spans.at(column);
    int contentStart = span.start;
    int contentEnd = span.end;
    while (contentStart < contentEnd
           && (raw.at(contentStart) == QLatin1Char(' ') || raw.at(contentStart) == QLatin1Char('\t'))) {
        ++contentStart;
    }
    while (contentEnd > contentStart
           && (raw.at(contentEnd - 1) == QLatin1Char(' ') || raw.at(contentEnd - 1) == QLatin1Char('\t'))) {
        --contentEnd;
    }
    if (contentStart == contentEnd)
        return span.start + (span.end - span.start) / 2;
    return contentEnd;
}

QVector<MarkdownTable> findMarkdownTables(const QStringList &lines)
{
    QVector<MarkdownTable> tables;
    const int count = lines.size();
    if (count < 2)
        return tables;

    int frontmatterEnd = -1;
    if (!lines.isEmpty() && lines.first().trimmed() == QStringLiteral("---")) {
        int closing = -1;
        for (int i = 1; i < count; ++i) {
            if (lines.at(i).trimmed() == QStringLiteral("---")) {
                closing = i;
                break;
            }
        }
        if (closing > 0) {
            frontmatterEnd = closing;
        } else {
            int unclosed = 0;
            for (int i = 1; i < count; ++i) {
                if (isBlankLine(lines.at(i)) || !frontmatterLineLooksValid(lines.at(i)))
                    break;
                unclosed = i;
            }
            frontmatterEnd = unclosed;
        }
    }

    bool inFence = false;
    QChar activeFenceChar;
    int activeFenceLength = 0;
    int i = 0;
    while (i < count) {
        if (i <= frontmatterEnd) {
            ++i;
            continue;
        }
        const QString &line = lines.at(i);
        if (inFence) {
            if (isFenceClose(line, activeFenceChar, activeFenceLength))
                inFence = false;
            ++i;
            continue;
        }
        QChar fenceChar;
        int fenceLength = 0;
        if (fenceRun(line, &fenceChar, &fenceLength)) {
            inFence = true;
            activeFenceChar = fenceChar;
            activeFenceLength = fenceLength;
            ++i;
            continue;
        }
        if (i + 1 >= count || leadingIndent(line) > 3 || isBlockquoteLine(line)
            || isBlankLine(line) || isAtxHeading(line)) {
            ++i;
            continue;
        }
        const QString &separatorRaw = lines.at(i + 1);
        if (leadingIndent(separatorRaw) > 3 || isBlockquoteLine(separatorRaw)
            || !looksLikeTableSeparator(separatorRaw)) {
            ++i;
            continue;
        }

        MarkdownTable table;
        QVector<CellSpan> headerSpans;
        QVector<CellSpan> separatorSpans;
        if (!parseTableRow(line, &table.header, &headerSpans)
            || !parseTableRow(separatorRaw, &table.separator, &separatorSpans)) {
            ++i;
            continue;
        }
        if (!isValidSeparatorRow(table.separator) || table.header.cells.isEmpty()
            || table.header.cells.size() != table.separator.cells.size()
            || (!rawRowHasPipe(line) && !rawRowHasPipe(separatorRaw))) {
            ++i;
            continue;
        }

        table.startLine = i;
        int j = i + 2;
        while (j < count) {
            const QString &rowRaw = lines.at(j);
            if (isBlankLine(rowRaw) || leadingIndent(rowRaw) > 3 || isBlockquoteLine(rowRaw)
                || lineStartsBlock(rowRaw) || !rawRowHasPipe(rowRaw)) {
                break;
            }
            QChar rowFenceChar;
            int rowFenceLength = 0;
            if (fenceRun(rowRaw, &rowFenceChar, &rowFenceLength))
                break;
            MarkdownTableRow row;
            QVector<CellSpan> rowSpans;
            if (!parseTableRow(rowRaw, &row, &rowSpans))
                break;
            table.rows.append(row);
            ++j;
        }
        table.endLine = j - 1;
        tables.append(table);
        i = j;
    }
    return tables;
}

bool findMarkdownTableAtLine(const QStringList &lines, int line, MarkdownTable *table,
                             int *logicalRow, bool *isSeparator)
{
    if (line < 0)
        return false;
    const QVector<MarkdownTable> tables = findMarkdownTables(lines);
    for (const MarkdownTable &candidate : tables) {
        if (line < candidate.startLine || line > candidate.endLine)
            continue;
        if (table)
            *table = candidate;
        if (isSeparator)
            *isSeparator = line == candidate.startLine + 1;
        if (logicalRow) {
            if (line <= candidate.startLine + 1)
                *logicalRow = 0;
            else
                *logicalRow = line - candidate.startLine - 1;
        }
        return true;
    }
    return false;
}
