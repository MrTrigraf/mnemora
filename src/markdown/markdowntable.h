#pragma once

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

struct MarkdownTableCell {
    QString raw;

    QString text() const { return raw.trimmed(); }
};

struct MarkdownTableRow {
    QString prefix;
    QString suffix;
    bool leadingPipe = false;
    bool trailingPipe = false;
    bool hasPipe = false;
    QVector<MarkdownTableCell> cells;

    QString serialize() const;
};

struct MarkdownTable {
    int startLine = -1;
    int endLine = -1;
    MarkdownTableRow header;
    MarkdownTableRow separator;
    QVector<MarkdownTableRow> rows;

    int columns() const { return header.cells.size(); }
    bool isValid() const
    {
        return startLine >= 0 && endLine >= startLine && columns() > 0
               && separator.cells.size() == columns();
    }
    QStringList serializeLines() const;
    QStringList formattedLines() const;

    static QStringList formattedEmpty(int columns, int rows);
};

bool looksLikeTableSeparator(const QString &raw);
QVector<QPair<int, int>> tableCellContentRanges(const QString &raw);
int markdownTableCellColumnAt(const QString &raw, int position);
int markdownTableCellCaretOffset(const QString &raw, int column);
QVector<MarkdownTable> findMarkdownTables(const QStringList &lines);
bool findMarkdownTableAtLine(const QStringList &lines, int line, MarkdownTable *table,
                             int *logicalRow = nullptr, bool *isSeparator = nullptr);
