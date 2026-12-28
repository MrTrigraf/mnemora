#include "editoritem.h"
#include "highlighter.h"
#include "lexer.h"
#include "markdowntable.h"
#include "searchcontroller.h"
#include "textdocument.h"
#include "../images/imageutils.h"
#include "../vault/vaultutils.h"

#include <QBuffer>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QImage>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QUrl>
#include <QVariantMap>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <sys/stat.h>

namespace {
constexpr int TabWidth = 4;
constexpr qreal TableCellPadding = 10.0;
constexpr qsizetype DataUriCollapseThreshold = 512;
const QString TableCellsMime = QStringLiteral("application/x-mnemora-table-cells");

struct DataUriDisplaySpan {
    qint64 sourceStart = 0;
    qint64 sourceEnd = 0;
    qsizetype displayStart = 0;
    qsizetype displayEnd = 0;
};

struct DisplayLineInfo {
    QString display;
    QVector<DataUriDisplaySpan> spans;
};

bool isBase64PayloadChar(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')
           || u == '+' || u == '/' || u == '=';
}

QVector<DataUriDisplaySpan> findLongDataUriPayloads(const QString &line)
{
    QVector<DataUriDisplaySpan> spans;
    qsizetype pos = 0;
    while (pos < line.size()) {
        const qsizetype dataAt = line.indexOf(QStringLiteral("data:image/"), pos,
                                              Qt::CaseInsensitive);
        if (dataAt < 0)
            break;
        const qsizetype comma = line.indexOf(QLatin1Char(','), dataAt);
        if (comma < 0 || comma - dataAt > 256) {
            pos = dataAt + 11;
            continue;
        }
        const QString header = line.mid(dataAt, comma - dataAt);
        if (!header.endsWith(QStringLiteral(";base64"), Qt::CaseInsensitive)) {
            pos = comma + 1;
            continue;
        }
        qsizetype end = comma + 1;
        while (end < line.size() && isBase64PayloadChar(line.at(end)))
            ++end;
        if (end - (comma + 1) > DataUriCollapseThreshold) {
            DataUriDisplaySpan span;
            span.sourceStart = comma + 1;
            span.sourceEnd = end;
            spans.append(span);
        }
        pos = end > comma + 1 ? end : comma + 1;
    }
    return spans;
}

void appendExpandedTabs(const QString &line, qint64 from, qint64 to, QString *out)
{
    if (!out)
        return;
    to = qMin<qint64>(to, line.size());
    for (qint64 i = qMax<qint64>(0, from); i < to; ++i) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('\t'))
            out->append(QStringLiteral("    "));
        else
            out->append(c);
    }
}

DisplayLineInfo buildDisplayLineInfo(const QString &line)
{
    DisplayLineInfo info;
    QVector<DataUriDisplaySpan> spans = findLongDataUriPayloads(line);
    if (spans.isEmpty()) {
        if (!line.contains(QLatin1Char('\t'))) {
            info.display = line;
            return info;
        }
        QString display;
        display.reserve(line.size() + 8);
        appendExpandedTabs(line, 0, line.size(), &display);
        info.display = display;
        return info;
    }
    QString display;
    display.reserve(qMin<qsizetype>(line.size(), 65536));
    qint64 src = 0;
    for (DataUriDisplaySpan &span : spans) {
        appendExpandedTabs(line, src, span.sourceStart, &display);
        span.displayStart = display.size();
        display.append(QChar(0x2026));
        span.displayEnd = display.size();
        src = span.sourceEnd;
    }
    appendExpandedTabs(line, src, line.size(), &display);
    info.display = display;
    info.spans = spans;
    return info;
}

qsizetype sourceToDisplayColumn(const DisplayLineInfo &info, const QString &line,
                                qint64 column)
{
    column = qBound<qint64>(0, column, line.size());
    if (info.spans.isEmpty()) {
        if (!line.contains(QLatin1Char('\t')))
            return static_cast<qsizetype>(column);
        qsizetype display = 0;
        for (qint64 i = 0; i < column; ++i)
            display += line.at(i) == QLatin1Char('\t') ? TabWidth : 1;
        return display;
    }
    qint64 src = 0;
    qsizetype display = 0;
    for (const DataUriDisplaySpan &span : info.spans) {
        const qint64 segEnd = qMin<qint64>(column, span.sourceStart);
        for (qint64 i = src; i < segEnd; ++i)
            display += line.at(i) == QLatin1Char('\t') ? TabWidth : 1;
        if (column <= span.sourceStart)
            return display;
        if (column < span.sourceEnd)
            return span.displayEnd;
        display += span.displayEnd - span.displayStart;
        src = span.sourceEnd;
        if (column == span.sourceEnd)
            return display;
    }
    for (qint64 i = src; i < column; ++i)
        display += line.at(i) == QLatin1Char('\t') ? TabWidth : 1;
    return display;
}

qint64 displayToSourceColumn(const DisplayLineInfo &info, const QString &line,
                             qsizetype displayCol)
{
    displayCol = qMax<qsizetype>(0, displayCol);
    if (info.spans.isEmpty() && !line.contains(QLatin1Char('\t')))
        return qBound<qint64>(0, displayCol, line.size());
    qint64 src = 0;
    qsizetype display = 0;
    int spanIndex = 0;
    while (src < line.size()) {
        if (spanIndex < info.spans.size()
            && src == info.spans.at(spanIndex).sourceStart) {
            const DataUriDisplaySpan &span = info.spans.at(spanIndex);
            const qsizetype width = span.displayEnd - span.displayStart;
            if (displayCol <= display)
                return src;
            if (displayCol < display + width)
                return span.sourceEnd;
            display += width;
            src = span.sourceEnd;
            ++spanIndex;
            continue;
        }
        const QChar c = line.at(src);
        const qsizetype step = c == QLatin1Char('\t') ? TabWidth : 1;
        if (displayCol <= display)
            return src;
        if (displayCol < display + step)
            return src + 1;
        display += step;
        ++src;
    }
    return line.size();
}

QByteArray encodeTableGrid(const QVector<QStringList> &rows)
{
    QJsonArray array;
    for (const QStringList &row : rows) {
        QJsonArray rowArray;
        for (const QString &cell : row)
            rowArray.append(cell);
        array.append(rowArray);
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QVector<QStringList> decodeTableGrid(const QByteArray &data)
{
    QVector<QStringList> rows;
    constexpr int MaxClipboardGridBytes = 8 * 1024 * 1024;
    if (data.isEmpty() || data.size() > MaxClipboardGridBytes)
        return rows;
    const QJsonDocument document = QJsonDocument::fromJson(data);
    if (!document.isArray())
        return rows;
    const QJsonArray array = document.array();
    for (const QJsonValue &rowValue : array) {
        if (!rowValue.isArray())
            continue;
        QStringList row;
        const QJsonArray rowArray = rowValue.toArray();
        for (const QJsonValue &cell : rowArray)
            row.append(cell.isString() ? cell.toString() : cell.toVariant().toString());
        rows.append(row);
    }
    return rows;
}

QStringList gridRowsFromText(const QString &text)
{
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList rows = normalized.split(QLatin1Char('\n'));
    while (rows.size() > 1 && rows.last().isEmpty())
        rows.removeLast();
    return rows;
}

bool tableGridHasText(const QVector<QStringList> &grid)
{
    for (const QStringList &row : grid) {
        for (const QString &cell : row) {
            if (!cell.trimmed().isEmpty())
                return true;
        }
    }
    return false;
}

QStringList formattedTableLinesFromGrid(const QVector<QStringList> &grid)
{
    if (grid.isEmpty())
        return {};
    int columns = 1;
    for (const QStringList &row : grid)
        columns = qMax(columns, static_cast<int>(row.size()));
    MarkdownTable table;
    for (int c = 0; c < columns; ++c) {
        const QString value = c < grid.first().size() ? grid.first().at(c) : QString();
        table.header.cells.append(MarkdownTableCell{value});
        table.separator.cells.append(MarkdownTableCell{QStringLiteral(":---:")});
    }
    for (int r = 1; r < grid.size(); ++r) {
        MarkdownTableRow row;
        for (int c = 0; c < columns; ++c) {
            const QString value = c < grid.at(r).size() ? grid.at(r).at(c) : QString();
            row.cells.append(MarkdownTableCell{value});
        }
        table.rows.append(row);
    }
    return table.formattedLines();
}

QVector<QStringList> tableGridFromText(const QString &text)
{
    QVector<QStringList> grid;
    const QStringList rows = gridRowsFromText(text);
    for (const QString &row : rows)
        grid.append(row.split(QLatin1Char('\t')));
    return grid;
}

void setTableClipboard(QClipboard *clipboard, const QString &text,
                       const QVector<QStringList> &grid)
{
    if (!clipboard)
        return;
    QMimeData *mime = new QMimeData();
    mime->setText(text);
    if (!grid.isEmpty())
        mime->setData(TableCellsMime, encodeTableGrid(grid));
    clipboard->setMimeData(mime);
}

void fillTableGrid(MarkdownTable *table, const QVector<QStringList> &grid,
                   int startRow, int startCol)
{
    if (!table || grid.isEmpty())
        return;
    const int rowCount = 1 + table->rows.size();
    const int columns = table->columns();
    for (int r = 0; r < grid.size() && startRow + r < rowCount; ++r) {
        const int logicalRow = startRow + r;
        MarkdownTableRow *row = nullptr;
        if (logicalRow == 0)
            row = &table->header;
        else if (logicalRow - 1 < table->rows.size())
            row = &table->rows[logicalRow - 1];
        if (!row)
            continue;
        const QStringList &values = grid.at(r);
        for (int c = 0; c < values.size() && startCol + c < columns; ++c) {
            const int col = startCol + c;
            while (row->cells.size() <= col)
                row->cells.append(MarkdownTableCell{QStringLiteral("  ")});
            row->cells[col].raw = QStringLiteral(" ") + values.at(c) + QStringLiteral(" ");
        }
    }
}
}

EditorItem::EditorItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setFlag(ItemAcceptsInputMethod, true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setFlag(ItemAcceptsDrops, true);
    setCursor(Qt::IBeamCursor);
    setOpaquePainting(true);
    setAntialiasing(true);

    m_highlighter = new Highlighter(this);
    connect(m_highlighter, &Highlighter::updated, this, [this] { update(); });

    m_markdownPreview = new MarkdownPreview(this);
    connect(m_markdownPreview, &MarkdownPreview::changed, this, [this] {
        invalidateLineLayout();
        emit caretRectChanged();
        emit caretVisibleChanged();
        update();
    });

    setImageCache(new ImageUtils::ImageCache(this));

    m_blinkTimer.setInterval(530);
    connect(&m_blinkTimer, &QTimer::timeout, this, [this] {
        if (!hasActiveFocus()) {
            m_blinkTimer.stop();
            return;
        }
        m_caretVisible = !m_caretVisible;
        emit caretVisibleChanged();
    });

    recomputeFont();
}

void EditorItem::setDocument(TextDocument *document)
{
    if (m_document == document)
        return;

    if (m_document)
        disconnect(m_document, nullptr, this, nullptr);

    m_document = document;
    m_contextImage = ContextImage();
    m_resize = ResizeState();
    m_tableDragActive = false;
    m_hoverImageLine = -1;
    m_hoverImageSourceStart = -1;
    if (m_imageCache)
        m_imageCache->invalidateDataUris();
    if (m_highlighter)
        m_highlighter->setDocument(document);
    if (m_markdownPreview)
        m_markdownPreview->setDocument(document);
    updateMarkdownPreviewState();
    if (m_document) {
        connect(m_document, &TextDocument::contentChanged, this, &EditorItem::onContentChanged);
        connect(m_document, &TextDocument::contentInvalidatedFrom, this,
                [this](qint64 offset) { m_pendingInvalidatedOffset = offset; });
        connect(m_document, &TextDocument::documentReset, this, &EditorItem::onDocumentReset);
        connect(m_document, &TextDocument::metadataChanged, this, &EditorItem::onMetadataChanged);
    }

    resetView();
    emit documentChanged();
}

void EditorItem::recomputeFont()
{
    m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (!m_fontFamily.isEmpty())
        m_font.setFamily(m_fontFamily);
    m_font.setStyleHint(QFont::Monospace);
    m_font.setPixelSize(m_fontPixelSize);
    const QFontMetricsF metrics(m_font);
    m_lineHeight = std::ceil(metrics.height() * 1.25);
    m_ascent = metrics.ascent();
    m_markdownCharWidth = metrics.averageCharWidth();
    for (int level = 1; level <= 6; ++level) {
        const QFontMetricsF headingMetrics(markdownFont(MarkdownRun(), level, false));
        m_headingHeights[level] = qMax<qreal>(m_lineHeight,
                                             std::ceil(headingMetrics.height() * 1.35));
    }
    invalidateLineLayout();
    clampScroll();
    emit caretRectChanged();
    emit fontChanged();
    emit layoutChanged();
    update();
}

void EditorItem::setFontFamily(const QString &family)
{
    if (m_fontFamily == family)
        return;
    m_fontFamily = family;
    recomputeFont();
}

void EditorItem::setFontPixelSize(int size)
{
    if (size < 8)
        size = 8;
    if (size > 48)
        size = 48;
    if (m_fontPixelSize == size)
        return;
    m_fontPixelSize = size;
    recomputeFont();
}

void EditorItem::setPreviewEnabled(bool enabled)
{
    if (m_previewEnabled == enabled)
        return;
    m_previewEnabled = enabled;
    updateMarkdownPreviewState();
    invalidateLineLayout();
    emit caretRectChanged();
    emit previewEnabledChanged();
    update();
}

void EditorItem::setLineNumbersVisible(bool visible)
{
    if (m_lineNumbersVisible == visible)
        return;
    m_lineNumbersVisible = visible;
    invalidateLineLayout();
    clampScroll();
    emit caretRectChanged();
    emit lineNumbersVisibleChanged();
    update();
}

bool EditorItem::previewActive() const
{
    return m_previewEnabled && m_languageId == LanguageId::Markdown && m_document
           && (!m_document->isLargeFileMode()
               || m_document->effectiveLengthWithoutDataUris()
                      <= TextDocument::LargeFileThresholdBytes);
}

bool EditorItem::markdownUsable() const
{
    return previewActive() && m_markdownPreview && m_markdownPreview->hasData()
           && m_document && m_markdownPreview->lineCount() == m_document->lineCount();
}

void EditorItem::updateMarkdownPreviewState()
{
    if (m_markdownPreview)
        m_markdownPreview->setActive(previewActive());
    invalidateLineLayout();
}

qreal EditorItem::gutterWidth() const
{
    if (!m_document || !m_lineNumbersVisible)
        return 0.0;
    int digits = 1;
    for (int n = m_document->lineCount(); n >= 1000; n /= 10)
        ++digits;
    digits = qMax(3, digits);
    return digits * m_markdownCharWidth + 28.0;
}

qreal EditorItem::leftPadding() const
{
    const qreal base = m_lineNumbersVisible ? 4.0 : qMax<qreal>(20.0, m_fontPixelSize * 1.75);
    if (!previewActive())
        return base;
    const qreal baseRight = m_lineNumbersVisible ? 24.0 : qMax<qreal>(28.0, m_fontPixelSize * 2.4);
    const qreal available = width() - gutterWidth() - base - baseRight;
    const qreal maxContent = qMax<qreal>(420.0, markdownCharWidth() * 96.0);
    if (available > maxContent + 80.0)
        return base + (available - maxContent) / 2.0;
    return base;
}

qreal EditorItem::rightPadding() const
{
    const qreal base = m_lineNumbersVisible ? 24.0 : qMax<qreal>(28.0, m_fontPixelSize * 2.4);
    if (!previewActive())
        return base;
    const qreal baseLeft = m_lineNumbersVisible ? 4.0 : qMax<qreal>(20.0, m_fontPixelSize * 1.75);
    const qreal available = width() - gutterWidth() - baseLeft - base;
    const qreal maxContent = qMax<qreal>(420.0, markdownCharWidth() * 96.0);
    if (available > maxContent + 80.0)
        return base + (available - maxContent) / 2.0;
    return base;
}

#define MNEMORA_EDITOR_COLOR_PROPERTY(Setter, Member)                                                \
    void EditorItem::Setter(const QColor &color)                                                     \
    {                                                                                                \
        if (Member == color)                                                                         \
            return;                                                                                  \
        Member = color;                                                                              \
        update();                                                                                    \
        emit colorsChanged();                                                                        \
    }

MNEMORA_EDITOR_COLOR_PROPERTY(setBackgroundColor, m_backgroundColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setForegroundColor, m_foregroundColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setLineNumberColor, m_lineNumberColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setSelectionColor, m_selectionColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setCaretColor, m_caretColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setCurrentLineColor, m_currentLineColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setMatchColor, m_matchColor)
MNEMORA_EDITOR_COLOR_PROPERTY(setCurrentMatchColor, m_currentMatchColor)

#undef MNEMORA_EDITOR_COLOR_PROPERTY

void EditorItem::setLanguage(LanguageId language)
{
    const QString name = LanguageRegistry::name(language);
    if (m_languageId == language && m_languageIdName == name)
        return;
    m_languageId = language;
    m_languageIdName = name;
    if (m_highlighter)
        m_highlighter->setLanguage(language);
    updateMarkdownPreviewState();
    invalidateLineLayout();
    if (m_completionActive) {
        m_completionActive = false;
        emit completionDismissed();
        emit completionChanged();
    }
    emit languageChanged();
    update();
}

void EditorItem::setLanguageId(const QString &id)
{
    setLanguage(LanguageRegistry::fromName(id));
}

void EditorItem::setLargeFileHighlightingEnabled(bool enabled)
{
    if (m_largeFileHighlightingEnabled == enabled)
        return;
    m_largeFileHighlightingEnabled = enabled;
    if (m_highlighter)
        m_highlighter->setLargeFileOverride(enabled);
    emit largeFileHighlightingChanged();
    update();
}

void EditorItem::setFrontmatterLabel(const QString &label)
{
    if (m_frontmatterLabel == label)
        return;
    m_frontmatterLabel = label;
    emit frontmatterLabelChanged();
    update();
}

QVariantMap EditorItem::syntaxColors() const
{
    return m_syntaxColorsMap;
}

void EditorItem::setSyntaxColors(const QVariantMap &colors)
{
    if (m_syntaxColorsMap == colors)
        return;
    m_syntaxColorsMap = colors;
    m_syntaxColors.clear();
    for (auto it = colors.constBegin(); it != colors.constEnd(); ++it) {
        QString key = it.key();
        if (key.startsWith(QStringLiteral("syntax.")))
            key = key.mid(7);
        QColor color;
        if (it.value().canConvert<QColor>())
            color = it.value().value<QColor>();
        else
            color = QColor(it.value().toString());
        if (color.isValid())
            m_syntaxColors.insert(key, color);
    }
    emit syntaxColorsChanged();
    update();
}

QVariantMap EditorItem::paletteColors() const
{
    return m_paletteColorsMap;
}

void EditorItem::setPaletteColors(const QVariantMap &colors)
{
    if (m_paletteColorsMap == colors)
        return;
    m_paletteColorsMap = colors;
    m_paletteColors.clear();
    for (auto it = colors.constBegin(); it != colors.constEnd(); ++it) {
        QColor color;
        if (it.value().canConvert<QColor>())
            color = it.value().value<QColor>();
        else
            color = QColor(it.value().toString());
        if (color.isValid())
            m_paletteColors.insert(it.key(), color);
    }
    emit colorsChanged();
    update();
}

void EditorItem::setNotes(NoteIndex *notes)
{
    if (m_notes == notes)
        return;
    m_notes = notes;
    emit notesChanged();
    update();
}

void EditorItem::setImageCache(ImageUtils::ImageCache *cache)
{
    if (m_imageCache == cache)
        return;
    if (m_imageCache && m_imageCache->parent() == this)
        m_imageCache->deleteLater();
    m_imageCache = cache;
    if (m_imageCache) {
        connect(m_imageCache, &ImageUtils::ImageCache::changed, this, [this] {
            invalidateLineLayout();
            emit caretRectChanged();
            update();
        });
    }
    invalidateLineLayout();
    emit imageCacheChanged();
    update();
}

void EditorItem::setImageCacheObject(QObject *cache)
{
    setImageCache(qobject_cast<ImageUtils::ImageCache *>(cache));
}

void EditorItem::setImageLabels(const QVariantMap &labels)
{
    if (m_imageLabels == labels)
        return;
    m_imageLabels = labels;
    emit imageLabelsChanged();
    update();
}

void EditorItem::setSearch(SearchController *search)
{
    if (m_search == search)
        return;
    if (m_search)
        disconnect(m_search, nullptr, this, nullptr);
    m_search = search;
    if (m_search) {
        connect(m_search, &SearchController::highlightsChanged, this, [this] { update(); });
        connect(m_search, &SearchController::matchActivated, this,
                [this](qint64 start, qint64 length) { revealRange(start, length, false); });
        m_search->setCursorOffset(m_cursor);
    }
    emit searchChanged();
    update();
}

void EditorItem::invalidateLineLayout() const
{
    m_lineLayoutDirty = true;
    m_lineLayoutDirtyFrom = 0;
    m_activeBlocksValid = false;
    m_paintRowCache.clear();
    m_rawRowCache.clear();
    m_tableWidthCache.clear();
}

void EditorItem::invalidateLineLayoutHeightsOnly() const
{
    m_lineLayoutDirty = true;
    m_lineLayoutDirtyFrom = 0;
}

void EditorItem::invalidateLineLayoutFromLine(int firstLine) const
{
    if (m_lineLayoutDirty)
        m_lineLayoutDirtyFrom = qMin(m_lineLayoutDirtyFrom, qMax(0, firstLine));
    else
        m_lineLayoutDirtyFrom = qMax(0, firstLine);
    m_lineLayoutDirty = true;
    m_activeBlocksValid = false;
    m_tableWidthCache.clear();
    if (firstLine <= 0) {
        m_paintRowCache.clear();
        m_rawRowCache.clear();
        return;
    }
    for (auto it = m_paintRowCache.begin(); it != m_paintRowCache.end();) {
        if (it.key() / 2 >= firstLine)
            it = m_paintRowCache.erase(it);
        else
            ++it;
    }
    for (auto it = m_rawRowCache.begin(); it != m_rawRowCache.end();) {
        if (it.key() >= firstLine)
            it = m_rawRowCache.erase(it);
        else
            ++it;
    }
}

qreal EditorItem::frontmatterLineHeight(int lineIndex, const MarkdownBlock &block) const
{
    if (lineIndex == block.startLine)
        return qMax<qreal>(m_lineHeight, 30.0);
    if (lineIndex == block.endLine)
        return 0.0;
    for (const MarkdownProperty &prop : block.frontmatterProperties) {
        if (prop.keyLine == lineIndex)
            return qMax<qreal>(m_lineHeight, 27.0);
        if (prop.itemLines.contains(lineIndex))
            return 0.0;
    }
    const QString raw = m_document ? m_document->lineText(lineIndex) : QString();
    if (raw.trimmed().isEmpty())
        return 0.0;
    return qMax<qreal>(m_lineHeight, 27.0);
}

qreal EditorItem::markdownBaseRowHeight(int lineIndex, const MarkdownLine &line,
                                        const MarkdownBlock &block) const
{
    if (block.kind == MarkdownBlockKind::Frontmatter)
        return frontmatterLineHeight(lineIndex, block);
    if (block.kind == MarkdownBlockKind::Table) {
        if (line.tableSeparator)
            return 0.0;
        return m_lineHeight;
    }
    if (line.headingLevel > 0)
        return m_headingHeights[qBound(1, line.headingLevel, 6)];
    return m_lineHeight;
}

bool EditorItem::markdownBlockWraps(const MarkdownBlock &block) const
{
    switch (block.kind) {
    case MarkdownBlockKind::Heading:
    case MarkdownBlockKind::Paragraph:
    case MarkdownBlockKind::ListItem:
    case MarkdownBlockKind::Callout:
    case MarkdownBlockKind::BlockQuote:
    case MarkdownBlockKind::HtmlBlock:
    case MarkdownBlockKind::CodeBlock:
        return true;
    default:
        return false;
    }
}

qreal EditorItem::markdownLineVisualHeight(int lineIndex, const MarkdownLine &line,
                                           const MarkdownBlock &block) const
{
    if (block.kind == MarkdownBlockKind::Table) {
        if (line.tableSeparator)
            return 0.0;
        return markdownTableRowHeightForLine(lineIndex, line, block);
    }
    if (!markdownBlockWraps(block))
        return markdownBaseRowHeight(lineIndex, line, block);
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    const int cacheKey = lineIndex * 2;
    const auto cacheIt = m_paintRowCache.constFind(cacheKey);
    if (cacheIt != m_paintRowCache.constEnd()
        && !cacheIt->requestImages
        && qFuzzyCompare(cacheIt->viewWidth + 1.0, width() + 1.0)
        && qFuzzyCompare(cacheIt->startX + 1.0, startX + 1.0)) {
        return cacheIt->totalHeight;
    }
    const qreal base = markdownBaseRowHeight(lineIndex, line, block);
    if (base <= 0.0)
        return base;
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
    const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, lineIndex, startX, available,
                                                               false, false);
    qreal totalHeight = base;
    if (!rows.isEmpty()) {
        const QVector<qreal> heights = markdownRowHeights(lineIndex, rows);
        qreal total = 0.0;
        for (qreal height : heights)
            total += height;
        totalHeight = qMax(base, total);
    }
    CachedPaintRows cached;
    cached.viewWidth = width();
    cached.startX = startX;
    cached.requestImages = false;
    cached.totalHeight = totalHeight;
    if (m_paintRowCache.size() > 4096)
        m_paintRowCache.clear();
    m_paintRowCache.insert(cacheKey, cached);
    return totalHeight;
}

QVector<qreal> EditorItem::markdownRowHeights(int lineIndex,
                                              const QVector<MarkdownRowLayout> &rows) const
{
    qreal base = m_lineHeight;
    if (m_markdownPreview) {
        const MarkdownLine &line = m_markdownPreview->line(lineIndex);
        if (line.blockIndex >= 0)
            base = markdownBaseRowHeight(lineIndex, line,
                                         m_markdownPreview->block(line.blockIndex));
    }
    QVector<qreal> heights;
    heights.reserve(rows.size());
    for (const MarkdownRowLayout &row : rows)
        heights.append(qMax(base, row.height));
    if (heights.isEmpty())
        heights.append(base);
    return heights;
}

int EditorItem::markdownRowIndexAt(int lineIndex, const QVector<MarkdownRowLayout> &rows,
                                   qreal localY, qreal *rowTop, qreal *rowHeight) const
{
    if (rows.isEmpty()) {
        if (rowTop)
            *rowTop = 0.0;
        if (rowHeight)
            *rowHeight = m_lineHeight;
        return 0;
    }
    const QVector<qreal> heights = markdownRowHeights(lineIndex, rows);
    qreal top = 0.0;
    for (int i = 0; i < rows.size(); ++i) {
        const qreal height = heights.value(i, m_lineHeight);
        if (localY < top + height || i + 1 == rows.size()) {
            if (rowTop)
                *rowTop = top;
            if (rowHeight)
                *rowHeight = height;
            return i;
        }
        top += height;
    }
    if (rowTop)
        *rowTop = top;
    if (rowHeight)
        *rowHeight = heights.last();
    return rows.size() - 1;
}

QVector<qreal> EditorItem::markdownTableColumnWidths(const MarkdownBlock &block) const
{
    if (!m_markdownPreview)
        return {};
    const auto cachedWidths = m_tableWidthCache.constFind(block.startLine);
    if (cachedWidths != m_tableWidthCache.constEnd())
        return cachedWidths.value();
    int cols = qMax(block.tableWidths.size(), 1);
    const int start = qMax(0, block.startLine);
    const int end = qMin(block.endLine, m_markdownPreview->lineCount() - 1);
    for (int line = start; line <= end; ++line) {
        const MarkdownLine &row = m_markdownPreview->line(line);
        if (!row.tableSeparator)
            cols = qMax(cols, row.tableCells.size());
    }
    QVector<qreal> widths(cols, 0.0);
    for (int line = start; line <= end; ++line) {
        const MarkdownLine &row = m_markdownPreview->line(line);
        if (row.tableSeparator)
            continue;
        for (int c = 0; c < row.tableCells.size() && c < cols; ++c) {
            qreal contentWidth = 0.0;
            for (const MarkdownRun &run : row.tableCells.at(c)) {
                const QFont font = markdownFont(run, 0, row.tableHeader);
                contentWidth += QFontMetricsF(font).horizontalAdvance(run.text);
            }
            widths[c] = qMax(widths[c], contentWidth);
        }
    }
    const qreal minimum = qMax<qreal>(56.0, m_fontPixelSize * 4.5);
    for (int c = 0; c < cols; ++c)
        widths[c] = qMax(minimum, widths[c] + 2.0 * TableCellPadding);
    qreal naturalTotal = 0.0;
    qreal widest = 0.0;
    for (qreal width : widths) {
        naturalTotal += width;
        widest = qMax(widest, width);
    }
    const qreal available = qMax<qreal>(120.0, width() - rightPadding() - textLeft());
    if (naturalTotal > available && cols > 0) {
        const qreal minAllowed = qMin<qreal>(qMax<qreal>(44.0, m_fontPixelSize * 3.6),
                                             available / cols);
        qreal low = minAllowed;
        qreal high = widest;
        for (int iteration = 0; iteration < 32; ++iteration) {
            const qreal mid = (low + high) / 2.0;
            qreal sum = 0.0;
            for (qreal width : widths)
                sum += qMin(width, mid);
            if (sum > available)
                high = mid;
            else
                low = mid;
        }
        qreal sum = 0.0;
        for (int c = 0; c < cols; ++c) {
            widths[c] = qMin(widths.at(c), low);
            sum += widths.at(c);
        }
        const qreal slack = available - sum;
        if (slack > 0.01)
            widths[cols - 1] += slack;
    }
    m_tableWidthCache.insert(block.startLine, widths);
    return widths;
}

QPointF EditorItem::markdownTableCursorPoint(int lineIndex, const MarkdownBlock &block,
                                             const MarkdownLine &line, int sourceColumn) const
{
    if (!m_document || !m_markdownPreview)
        return QPointF(textLeft() - m_xOffset, lineY(lineIndex));
    if (line.tableSeparator)
        return QPointF(textLeft() - m_xOffset, lineY(lineIndex));

    const QString rawLine = m_document->lineText(lineIndex);
    QVector<qreal> widths = markdownTableColumnWidths(block);
    const int cols = qMax(widths.size(), line.tableCells.size());
    if (cols <= 0)
        return QPointF(textLeft() - m_xOffset, lineY(lineIndex));
    while (widths.size() < cols)
        widths.append(qMax<qreal>(56.0, m_fontPixelSize * 4.5));
    int column = markdownTableCellColumnAt(rawLine, sourceColumn);
    column = qBound(0, column, cols - 1);

    qreal colX = textLeft() - m_xOffset;
    for (int c = 0; c < column; ++c)
        colX += widths.at(c);
    const qreal colWidth = widths.at(column);
    const qreal inner = qMax<qreal>(20.0, colWidth - 2.0 * TableCellPadding);
    const QVector<MarkdownRun> cellRuns = line.tableCells.value(column);
    MarkdownLine cellLine;
    cellLine.runs = cellRuns;
    cellLine.align = block.tableAligns.value(column, 0);
    const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
            cellLine, lineIndex, colX + TableCellPadding, inner, line.tableHeader, false);

    int maxRows = 1;
    for (int c = 0; c < cols; ++c) {
        const QVector<MarkdownRun> runs = line.tableCells.value(c);
        if (runs.isEmpty())
            continue;
        MarkdownLine probe;
        probe.runs = runs;
        probe.align = block.tableAligns.value(c, 0);
        const qreal probeInner = qMax<qreal>(20.0, widths.at(c) - 2.0 * TableCellPadding);
        const QVector<MarkdownRowLayout> probeRows = layoutMarkdownRows(
                probe, lineIndex, 0.0, probeInner, line.tableHeader, false);
        maxRows = qMax(maxRows, probeRows.size());
    }
    const qreal rowHeight = lineHeightAt(lineIndex);
    const qreal topPad = qMax<qreal>(0.0, (rowHeight - maxRows * m_lineHeight) / 2.0);

    int rowIndex = 0;
    qreal x = colX + TableCellPadding;
    if (!rows.isEmpty() && !cellRuns.isEmpty()) {
        bool found = false;
        int bestDistance = std::numeric_limits<int>::max();
        qreal bestX = x;
        int bestRow = 0;
        for (int r = 0; r < rows.size(); ++r) {
            for (const MarkdownRunLayout &layout : rows.at(r).layouts) {
                if (layout.embed || layout.image)
                    continue;
                if (layout.sourceStart < 0)
                    continue;
                const int start = layout.sourceStart;
                const int end = qMax(start, layout.sourceEnd);
                const int target = qBound(start, sourceColumn, end);
                const int local = qBound(0, target - start, static_cast<int>(layout.text.size()));
                const qreal candidateX = layout.x
                        + QFontMetricsF(layout.font).horizontalAdvance(layout.text.left(local));
                if (sourceColumn >= start && sourceColumn <= end) {
                    x = candidateX;
                    rowIndex = r;
                    found = true;
                    break;
                }
                const int distance = qAbs(sourceColumn - target);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    bestX = candidateX;
                    bestRow = r;
                }
            }
            if (found)
                break;
        }
        if (!found && bestDistance != std::numeric_limits<int>::max()) {
            x = bestX;
            rowIndex = bestRow;
            found = true;
        }
        if (!found) {
            const int alignment = block.tableAligns.value(column, 0);
            if (alignment == 1)
                x = colX + colWidth / 2.0;
            else if (alignment == 2)
                x = colX + colWidth - TableCellPadding;
            else
                x = colX + TableCellPadding;
        }
    } else {
        const int alignment = block.tableAligns.value(column, 0);
        if (alignment == 1)
            x = colX + colWidth / 2.0;
        else if (alignment == 2)
            x = colX + colWidth - TableCellPadding;
        else
            x = colX + TableCellPadding;
    }
    return QPointF(x, lineY(lineIndex) + topPad + rowIndex * m_lineHeight);
}

qreal EditorItem::markdownTableRowHeightForLine(int lineIndex, const MarkdownLine &line,
                                                const MarkdownBlock &block) const
{
    Q_UNUSED(lineIndex);
    if (line.tableSeparator)
        return 0.0;
    const QVector<qreal> widths = markdownTableColumnWidths(block);
    const int cols = qMax(widths.size(), line.tableCells.size());
    int maxRows = 1;
    for (int c = 0; c < cols; ++c) {
        const QVector<MarkdownRun> sourceRuns = line.tableCells.value(c);
        if (sourceRuns.isEmpty())
            continue;
        QVector<MarkdownRun> runs = sourceRuns;
        if (line.tableHeader) {
            for (MarkdownRun &run : runs) {
                if (run.color == MdColorDefault && !run.customColor.isValid()
                    && run.tokenKind == 0)
                    run.style |= MdStyleBold;
            }
        }
        MarkdownLine cellLine;
        cellLine.runs = runs;
        cellLine.align = block.tableAligns.value(c, 0);
        const qreal colWidth = widths.value(c, qMax<qreal>(44.0, m_fontPixelSize * 3.6));
        const qreal inner = qMax<qreal>(20.0, colWidth - 2.0 * TableCellPadding);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
                cellLine, lineIndex, textLeft() - m_xOffset + TableCellPadding, inner, line.tableHeader);
        maxRows = qMax(maxRows, rows.size());
    }
    return qMax<qreal>(26.0, maxRows * m_lineHeight + 10.0);
}

void EditorItem::ensureLineLayout() const
{
    if (m_markdownPreview && previewActive() && m_markdownPreview->active())
        m_markdownPreview->ensureParsed();
    const int count = m_document ? m_document->lineCount() : 0;
    if (!m_lineLayoutDirty && m_lineLayoutCount == count)
        return;
    m_lineLayoutDirty = false;
    m_lineLayoutCount = count;
    const bool sameShape = m_lineHeights.size() == count && m_lineTops.size() == count + 1;
    if (count <= 0) {
        m_lineHeights.resize(0);
        m_lineTops.resize(1);
        m_lineTops[0] = 0.0;
        m_lineLayoutActiveBlocks.clear();
        m_lineLayoutHadPreview = false;
        m_lineLayoutDirtyFrom = 0;
        return;
    }
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_markdownPreview->lineCount() == count;
    QSet<int> active;
    if (preview)
        active = activeMarkdownBlocks();
    int startLine = 0;
    if (sameShape && m_lineLayoutDirtyFrom > 0 && preview == m_lineLayoutHadPreview
        && active == m_lineLayoutActiveBlocks && m_lineLayoutDirtyFrom < count) {
        startLine = m_lineLayoutDirtyFrom;
    }
    m_lineHeights.resize(count);
    m_lineTops.resize(count + 1);
    qreal y = startLine == 0 ? 0.0 : m_lineTops.at(startLine);
    for (int line = startLine; line < count; ++line) {
        qreal height = m_lineHeight;
        if (preview && lineRenderedNow(line, active)) {
            const MarkdownLine &ml = m_markdownPreview->line(line);
            if (ml.blockIndex >= 0) {
                const MarkdownBlock &mb = m_markdownPreview->block(ml.blockIndex);
                height = markdownLineVisualHeight(line, ml, mb);
            }
        } else if (rawLineWraps()) {
            height = m_lineHeight * rawRowsForLine(line).size();
        }
        if (height < 0.0)
            height = 0.0;
        m_lineTops[line] = y;
        m_lineHeights[line] = height;
        y += height;
    }
    m_lineTops[count] = y;
    m_lineLayoutActiveBlocks = active;
    m_lineLayoutHadPreview = preview;
    m_lineLayoutDirtyFrom = 0;
}

qreal EditorItem::lineTopOffset(int lineIndex) const
{
    ensureLineLayout();
    const int count = m_lineHeights.size();
    if (count <= 0)
        return 0.0;
    lineIndex = qBound(0, lineIndex, count - 1);
    return m_lineTops.at(lineIndex);
}

qreal EditorItem::lineHeightAt(int lineIndex) const
{
    ensureLineLayout();
    const int count = m_lineHeights.size();
    if (count <= 0)
        return m_lineHeight;
    lineIndex = qBound(0, lineIndex, count - 1);
    return m_lineHeights.at(lineIndex);
}

qreal EditorItem::lineY(int lineIndex) const
{
    return topPadding() + lineTopOffset(lineIndex) - m_scrollY;
}

int EditorItem::lineAtContentY(qreal contentY) const
{
    ensureLineLayout();
    const int count = m_lineHeights.size();
    if (count <= 0)
        return 0;
    if (contentY <= 0.0)
        return 0;
    if (contentY >= m_lineTops.at(count))
        return count - 1;
    const auto it = std::upper_bound(m_lineTops.constBegin(), m_lineTops.constEnd(), contentY);
    int line = static_cast<int>(it - m_lineTops.constBegin()) - 1;
    return qBound(0, line, count - 1);
}

qreal EditorItem::contentHeight() const
{
    if (!m_document)
        return topPadding() * 2.0;
    ensureLineLayout();
    return topPadding() * 2.0 + (m_lineTops.isEmpty() ? 0.0 : m_lineTops.last());
}

qreal EditorItem::maxScrollY() const
{
    return qMax<qreal>(0.0, contentHeight() - height());
}

void EditorItem::setScrollY(qreal value)
{
    value = qBound<qreal>(0.0, value, maxScrollY());
    if (qFuzzyCompare(value + 1.0, m_scrollY + 1.0))
        return;
    m_scrollY = value;
    m_hoverImageLine = -1;
    m_hoverImageSourceStart = -1;
    emit scrollChanged();
    emit caretRectChanged();
    update();
}

void EditorItem::clampScroll()
{
    const qreal bounded = qBound<qreal>(0.0, m_scrollY, maxScrollY());
    if (!qFuzzyCompare(bounded + 1.0, m_scrollY + 1.0)) {
        m_scrollY = bounded;
        emit scrollChanged();
    }
    if (m_xOffset < 0.0)
        m_xOffset = 0.0;
    emit caretRectChanged();
}

void EditorItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    invalidateLineLayout();
    m_hoverImageLine = -1;
    m_hoverImageSourceStart = -1;
    clampScroll();
    emit caretRectChanged();
    emit layoutChanged();
    update();
}

void EditorItem::resetView()
{
    m_cursor = 0;
    m_anchor = 0;
    m_scrollY = 0.0;
    m_xOffset = 0.0;
    m_preedit.clear();
    m_dragging = false;
    m_completionActive = false;
    m_completionSuppressed = false;
    m_hoverImageLine = -1;
    m_hoverImageSourceStart = -1;
    m_pendingInvalidatedOffset = -1;
    invalidateLineLayout();
    emit completionDismissed();
    clampScroll();
    emit scrollChanged();
    emit layoutChanged();
    emit cursorChanged();
    emit caretRectChanged();
    emit caretVisibleChanged();
    if (m_search)
        m_search->setCursorOffset(0);
    update();
}

void EditorItem::onDocumentReset()
{
    m_contextImage = ContextImage();
    m_resize = ResizeState();
    m_tableDragActive = false;
    m_tableSelectionActive = false;
    m_tableSelectionActive = false;
    if (m_imageCache)
        m_imageCache->invalidateDataUris();
    resetView();
}

void EditorItem::onMetadataChanged()
{
    updateMarkdownPreviewState();
    emit caretRectChanged();
    update();
}

void EditorItem::onContentChanged()
{
    if (!m_document)
        return;
    m_tableSelectionActive = false;
    const qint64 length = m_document->length();
    m_cursor = qBound<qint64>(0, m_cursor, length);
    m_anchor = qBound<qint64>(0, m_anchor, length);
    const int count = m_document->lineCount();
    int firstDirtyLine = 0;
    if (m_pendingInvalidatedOffset >= 0 && m_lineLayoutCount == count)
        firstDirtyLine = qMax(0, m_document->lineForOffset(m_pendingInvalidatedOffset));
    m_pendingInvalidatedOffset = -1;
    if (firstDirtyLine > 0)
        invalidateLineLayoutFromLine(firstDirtyLine);
    else
        invalidateLineLayout();
    clampScroll();
    if (!m_suppressAutoEnsure)
        ensureCursorVisible();
    updateCursorMetrics();
    emit layoutChanged();
    update();
}

void EditorItem::updateCursorMetrics()
{
    invalidateLineLayoutIfActiveChanged();
    if (m_search)
        m_search->setCursorOffset(m_cursor);
    emit cursorChanged();
    emit caretRectChanged();
    emit caretVisibleChanged();
    updateCompletion();
}

void EditorItem::restartBlink()
{
    m_caretVisible = true;
    emit caretVisibleChanged();
    if (hasActiveFocus())
        m_blinkTimer.start();
    else
        m_blinkTimer.stop();
}

void EditorItem::focusEditor()
{
    forceActiveFocus(Qt::OtherFocusReason);
    restartBlink();
}

int EditorItem::cursorLine() const
{
    if (!m_document)
        return 1;
    return m_document->lineForOffset(m_cursor) + 1;
}

int EditorItem::cursorColumn() const
{
    if (!m_document)
        return 1;
    const int line = m_document->lineForOffset(m_cursor);
    return static_cast<int>(m_cursor - m_document->lineStart(line)) + 1;
}

QRectF EditorItem::caretRect() const
{
    if (!m_document)
        return {};
    const QPointF point = cursorPoint();
    return QRectF(point.x(), point.y() + 2.0, 2.0,
                  qMax<qreal>(2.0, m_lineHeight - 4.0));
}

bool EditorItem::caretVisible() const
{
    if (!m_document || !hasActiveFocus() || !m_caretVisible || m_tableSelectionActive)
        return false;
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_markdownPreview->lineCount() == m_document->lineCount();
    if (!preview)
        return true;
    const int caretLine = m_document->lineForOffset(m_cursor);
    if (!lineRenderedNow(caretLine, activeMarkdownBlocks()))
        return true;
    const MarkdownLine &line = m_markdownPreview->line(caretLine);
    if (line.blockIndex >= 0
        && m_markdownPreview->block(line.blockIndex).kind == MarkdownBlockKind::Table
        && tableEditingAvailable()) {
        return true;
    }
    return false;
}

int EditorItem::selectionLength() const
{
    if (!m_document)
        return 0;
    return static_cast<int>(selectionEnd() - selectionStart());
}

int EditorItem::selectionCharacters() const
{
    if (!m_document)
        return 0;
    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    if (end <= start)
        return 0;
    const QString text = m_document->slice(start, end - start);
    int count = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i).isHighSurrogate() && i + 1 < text.size()
            && text.at(i + 1).isLowSurrogate()) {
            ++i;
        }
        ++count;
    }
    return count;
}

QString EditorItem::selectedText() const
{
    if (!m_document)
        return {};
    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    if (end <= start)
        return {};
    return m_document->slice(start, end - start);
}

void EditorItem::revealRange(qint64 start, qint64 length, bool focusEditor)
{
    if (!m_document)
        return;
    const qint64 docLength = m_document->length();
    start = qBound<qint64>(0, start, docLength);
    const qint64 end = qBound<qint64>(start, start + qMax<qint64>(0, length), docLength);
    m_anchor = start;
    m_cursor = end;
    m_preedit.clear();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
    if (focusEditor) {
        forceActiveFocus(Qt::OtherFocusReason);
        restartBlink();
    }
}

void EditorItem::goToLine(int line)
{
    if (!m_document || m_document->lineCount() <= 0)
        return;
    line = qBound(0, line, m_document->lineCount() - 1);
    setCaret(m_document->lineStart(line), false);
}

void EditorItem::insertTextAtCursor(const QString &text)
{
    if (!m_document || text.isEmpty())
        return;
    replaceSelection(text);
}

void EditorItem::insertTextAtPosition(qreal x, qreal y, const QString &text)
{
    if (!m_document || text.isEmpty())
        return;
    const qint64 pos = positionAt(QPointF(x, y));
    m_cursor = qBound<qint64>(0, pos, m_document->length());
    m_anchor = m_cursor;
    replaceSelection(text);
}

void EditorItem::applyWikiCompletion(const QString &text)
{
    if (!m_document || !m_completionActive)
        return;
    const qint64 start = qBound<qint64>(0, m_completionStart, m_document->length());
    const qint64 end = qBound<qint64>(start, m_cursor, m_document->length());
    m_suppressCompletionUpdate = true;
    m_suppressAutoEnsure = true;
    m_document->edit(start, end - start, text);
    m_suppressAutoEnsure = false;
    m_suppressCompletionUpdate = false;
    m_cursor = start + text.size();
    m_anchor = m_cursor;
    m_preedit.clear();
    m_completionActive = false;
    m_completionSuppressed = false;
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
}

void EditorItem::cancelCompletion()
{
    if (!m_completionActive)
        return;
    m_completionActive = false;
    m_completionSuppressed = true;
    emit completionDismissed();
    emit completionChanged();
}

void EditorItem::updateCompletion()
{
    if (m_suppressCompletionUpdate)
        return;
    if (!m_document || m_languageId != LanguageId::Markdown) {
        if (m_completionActive) {
            m_completionActive = false;
            emit completionDismissed();
            emit completionChanged();
        }
        return;
    }
    const int line = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(line);
    const QString prefix = m_document->slice(lineStart, m_cursor - lineStart);
    const int open = prefix.lastIndexOf(QStringLiteral("[["));
    bool found = false;
    bool headingMode = false;
    QString notePart;
    QString headingPart;
    qint64 startOffset = 0;
    if (open >= 0) {
        const QString after = prefix.mid(open + 2);
        if (!after.contains(QLatin1Char(']')) && !after.contains(QLatin1Char('|'))
            && !after.contains(QLatin1Char('\n'))) {
            found = true;
            startOffset = lineStart + open;
            const int hash = after.indexOf(QLatin1Char('#'));
            if (hash >= 0) {
                headingMode = true;
                notePart = after.left(hash).trimmed();
                headingPart = after.mid(hash + 1);
            } else {
                notePart = after.trimmed();
            }
        }
    }
    if (!found)
        m_completionSuppressed = false;
    if (!found || m_completionSuppressed) {
        if (m_completionActive) {
            m_completionActive = false;
            emit completionDismissed();
            emit completionChanged();
        }
        return;
    }
    m_completionStart = startOffset;
    m_completionNote = notePart;
    m_completionHeadingMode = headingMode;
    if (!m_completionActive) {
        m_completionActive = true;
        emit completionChanged();
    }
    emit completionRequested(notePart, headingPart, headingMode,
                             QRectF(cursorPoint(), QSizeF(2.0, m_lineHeight)));
}

qint64 EditorItem::selectionStart() const
{
    return qMin(m_anchor, m_cursor);
}

qint64 EditorItem::selectionEnd() const
{
    return qMax(m_anchor, m_cursor);
}

QString EditorItem::displayLine(const QString &line)
{
    return buildDisplayLineInfo(line).display;
}

qsizetype EditorItem::displayColumn(const QString &line, qint64 column)
{
    return sourceToDisplayColumn(buildDisplayLineInfo(line), line, column);
}

qreal EditorItem::columnX(const QString &line, qint64 column) const
{
    const DisplayLineInfo info = buildDisplayLineInfo(line);
    const qsizetype displayCol = sourceToDisplayColumn(info, line, column);
    const QFontMetricsF metrics(m_font);
    return metrics.horizontalAdvance(info.display.left(displayCol));
}

bool EditorItem::rawLineWraps() const
{
    return previewActive();
}

int EditorItem::sourceColumnForDisplayColumn(const QString &line, int displayCol) const
{
    const DisplayLineInfo info = buildDisplayLineInfo(line);
    return static_cast<int>(qBound<qint64>(0, displayToSourceColumn(info, line, displayCol),
                                            line.size()));
}

QVector<QPair<int, int>> EditorItem::wrapDisplayRows(const QString &display, qreal available) const
{
    QVector<QPair<int, int>> rows;
    const int n = display.size();
    if (n == 0) {
        rows.append(qMakePair(0, 0));
        return rows;
    }
    const QFontMetricsF metrics(m_font);
    const qreal maxWidth = qMax<qreal>(40.0, available);
    QVector<qreal> prefix(n + 1, 0.0);
    for (int i = 0; i < n; ++i)
        prefix[i + 1] = prefix[i] + metrics.horizontalAdvance(display.at(i));
    int start = 0;
    while (start < n) {
        if (prefix.at(n) - prefix.at(start) <= maxWidth) {
            rows.append(qMakePair(start, n));
            break;
        }
        int low = start + 1;
        int high = n;
        int best = start + 1;
        while (low <= high) {
            const int mid = (low + high) / 2;
            if (prefix.at(mid) - prefix.at(start) <= maxWidth) {
                best = mid;
                low = mid + 1;
            } else {
                high = mid - 1;
            }
        }
        int end = best;
        if (end < n && !display.at(end - 1).isSpace()) {
            for (int k = end - 1; k > start; --k) {
                if (display.at(k).isSpace()) {
                    end = k + 1;
                    break;
                }
            }
        }
        if (end <= start)
            end = qMin(n, start + 1);
        rows.append(qMakePair(start, end));
        start = end;
    }
    return rows;
}

QVector<QPair<int, int>> EditorItem::rawRowsForLine(int lineIndex) const
{
    if (!m_document || !rawLineWraps())
        return {qMakePair(0, 0)};
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - textLeft());
    const auto cached = m_rawRowCache.constFind(lineIndex);
    if (cached != m_rawRowCache.constEnd()
        && qFuzzyCompare(cached->available + 1.0, available + 1.0))
        return cached->rows;
    const QString display = displayLine(m_document->lineText(lineIndex));
    const QVector<QPair<int, int>> rows = wrapDisplayRows(display, available);
    if (m_rawRowCache.size() > 4096)
        m_rawRowCache.clear();
    m_rawRowCache.insert(lineIndex, CachedRawRows{available, rows});
    return rows;
}

QPointF EditorItem::cursorPoint() const
{
    if (!m_document)
        return QPointF(leftPadding(), topPadding());
    const int line = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(line);
    if (previewActive() && m_markdownPreview) {
        if (markdownUsable() && lineRenderedNow(line, activeMarkdownBlocks())) {
            const MarkdownLine &ml = m_markdownPreview->line(line);
            if (ml.blockIndex >= 0) {
                const MarkdownBlock &block = m_markdownPreview->block(ml.blockIndex);
                if (block.kind == MarkdownBlockKind::Table && tableEditingAvailable()) {
                    return markdownTableCursorPoint(
                            line, block, ml, static_cast<int>(m_cursor - lineStart));
                }
            }
        }
    }
    const QString lineText = m_document->lineText(line);
    if (rawLineWraps()) {
        const QString display = displayLine(lineText);
        const int displayCol = static_cast<int>(displayColumn(lineText, m_cursor - lineStart));
        const QVector<QPair<int, int>> rows = rawRowsForLine(line);
        int row = rows.size() - 1;
        for (int r = 0; r < rows.size(); ++r) {
            if (displayCol < rows.at(r).second) {
                row = r;
                break;
            }
        }
        const int localEnd = qBound(rows.at(row).first, displayCol, rows.at(row).second);
        const QFontMetricsF metrics(m_font);
        const qreal x = textLeft() - m_xOffset
                        + metrics.horizontalAdvance(display.mid(rows.at(row).first,
                                                                localEnd - rows.at(row).first));
        return QPointF(x, lineY(line) + row * m_lineHeight);
    }
    const qreal x = textLeft() + columnX(lineText, m_cursor - lineStart) - m_xOffset;
    return QPointF(x, lineY(line));
}

void EditorItem::ensureCursorVisible()
{
    if (!m_document)
        return;

    invalidateLineLayoutIfActiveChanged();
    const int line = m_document->lineForOffset(m_cursor);
    const qreal lineTop = topPadding() + lineTopOffset(line);
    const qreal rowHeight = qMax(m_lineHeight, lineHeightAt(line));
    const qreal viewHeight = height();
    if (lineTop < m_scrollY + topPadding()) {
        setScrollY(lineTop - topPadding());
    } else if (lineTop + rowHeight > m_scrollY + viewHeight) {
        setScrollY(lineTop + rowHeight - viewHeight + 2.0);
    }

    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    qreal x = 0.0;
    if (rawLineWraps()) {
        const QPointF point = cursorPoint();
        x = point.x() - textLeft() + m_xOffset;
    } else {
        x = columnX(lineText, m_cursor - lineStart);
    }
    const qreal available = qMax<qreal>(20.0, width() - gutterWidth() - leftPadding() - rightPadding());
    if (x - m_xOffset < 0.0)
        m_xOffset = x;
    else if (x - m_xOffset > available)
        m_xOffset = x - available;
    if (m_xOffset < 0.0)
        m_xOffset = 0.0;
}

qint64 EditorItem::previousCharacter(qint64 pos) const
{
    if (!m_document || pos <= 0)
        return 0;
    pos = qMin(pos, m_document->length());
    if (pos >= 2) {
        const QString pair = m_document->slice(pos - 2, 2);
        if (pair.size() == 2 && pair.at(0).isHighSurrogate() && pair.at(1).isLowSurrogate())
            return pos - 2;
    }
    return pos - 1;
}

qint64 EditorItem::nextCharacter(qint64 pos) const
{
    if (!m_document)
        return 0;
    const qint64 length = m_document->length();
    if (pos >= length)
        return length;
    if (pos + 1 < length) {
        const QString pair = m_document->slice(pos, 2);
        if (pair.size() == 2 && pair.at(0).isHighSurrogate() && pair.at(1).isLowSurrogate())
            return pos + 2;
    }
    return pos + 1;
}

qint64 EditorItem::wordLeft(qint64 pos) const
{
    if (!m_document)
        return 0;
    pos = qBound<qint64>(0, pos, m_document->length());
    const auto charAt = [this](qint64 offset) {
        const QString ch = m_document->slice(offset, 1);
        return ch.isEmpty() ? QChar() : ch.at(0);
    };
    while (pos > 0 && charAt(pos - 1).isSpace())
        --pos;
    while (pos > 0 && !charAt(pos - 1).isSpace())
        --pos;
    return pos;
}

qint64 EditorItem::wordRight(qint64 pos) const
{
    if (!m_document)
        return 0;
    const qint64 length = m_document->length();
    pos = qBound<qint64>(0, pos, length);
    const auto charAt = [this](qint64 offset) {
        const QString ch = m_document->slice(offset, 1);
        return ch.isEmpty() ? QChar() : ch.at(0);
    };
    while (pos < length && !charAt(pos).isSpace())
        ++pos;
    while (pos < length && charAt(pos).isSpace())
        ++pos;
    return pos;
}

qint64 EditorItem::positionAt(const QPointF &point) const
{
    if (!m_document)
        return 0;
    const qreal contentY = point.y() - topPadding() + m_scrollY;
    const int line = lineAtContentY(contentY);
    if (previewActive() && m_markdownPreview) {
        m_markdownPreview->ensureParsed();
        if (markdownUsable() && lineRenderedNow(line, activeMarkdownBlocks()))
            return renderedPositionAt(line, point);
    }
    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    const QString display = displayLine(lineText);
    const QFontMetricsF metrics(m_font);
    const qreal target = point.x() - textLeft() + m_xOffset;

    if (rawLineWraps()) {
        const QVector<QPair<int, int>> rows = rawRowsForLine(line);
        const int row = qBound(0,
                static_cast<int>(std::floor((point.y() - lineY(line)) / m_lineHeight)),
                rows.size() - 1);
        const int rowStart = rows.at(row).first;
        const int rowEnd = rows.at(row).second;
        int displayCol = rowStart;
        qreal x = 0.0;
        int i = rowStart;
        while (i < rowEnd) {
            int step = 1;
            if (display.at(i).isHighSurrogate() && i + 1 < rowEnd
                && display.at(i + 1).isLowSurrogate())
                step = 2;
            const qreal width = metrics.horizontalAdvance(display.mid(i, step));
            if (target < x + width / 2.0)
                break;
            x += width;
            i += step;
            displayCol = i;
        }
        const int sourceCol = sourceColumnForDisplayColumn(lineText, displayCol);
        return lineStart + qBound(0, sourceCol, lineText.size());
    }

    qsizetype displayPos = 0;
    qint64 sourceCol = 0;
    qreal x = 0.0;
    while (sourceCol < lineText.size() && displayPos < display.size()) {
        qsizetype sourceStep = 1;
        const QChar current = lineText.at(static_cast<qsizetype>(sourceCol));
        if (current == QLatin1Char('\t')) {
            sourceStep = 1;
        } else if (current.isHighSurrogate() && sourceCol + 1 < lineText.size()
                   && lineText.at(static_cast<qsizetype>(sourceCol + 1)).isLowSurrogate()) {
            sourceStep = 2;
        }
        const qsizetype displayStep = current == QLatin1Char('\t') ? TabWidth : sourceStep;
        const qreal width = metrics.horizontalAdvance(display.mid(displayPos, displayStep));
        if (target < x + width / 2.0)
            break;
        x += width;
        displayPos += displayStep;
        sourceCol += sourceStep;
    }

    qint64 offset = lineStart + sourceCol;
    if (offset > 0 && offset < m_document->length()) {
        const QString around = m_document->slice(offset - 1, 2);
        if (around.size() == 2 && around.at(0).isHighSurrogate() && around.at(1).isLowSurrogate())
            offset -= 1;
    }
    return offset;
}

void EditorItem::setCaret(qint64 offset, bool extendSelection)
{
    if (!m_document)
        return;
    offset = qBound<qint64>(0, offset, m_document->length());
    if (!extendSelection)
        m_anchor = offset;
    m_cursor = offset;
    m_preedit.clear();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
}

void EditorItem::clearSelection()
{
    m_anchor = m_cursor;
    updateCursorMetrics();
    update();
}

void EditorItem::replaceSelection(const QString &text)
{
    if (!m_document)
        return;
    m_completionSuppressed = false;
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    if (start == end && normalized.isEmpty())
        return;

    m_suppressAutoEnsure = true;
    m_document->edit(start, end - start, normalized);
    m_suppressAutoEnsure = false;
    m_cursor = start + normalized.size();
    m_anchor = m_cursor;
    m_preedit.clear();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
}

void EditorItem::deleteSelection()
{
    if (!m_document)
        return;
    m_completionSuppressed = false;
    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    if (start == end)
        return;
    m_suppressAutoEnsure = true;
    m_document->edit(start, end - start, QString());
    m_suppressAutoEnsure = false;
    m_cursor = start;
    m_anchor = start;
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
}

void EditorItem::copySelection() const
{
    if (!m_document)
        return;
    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    if (start == end)
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(m_document->slice(start, end - start));
}

void EditorItem::cutSelection()
{
    if (!m_document || selectionStart() == selectionEnd())
        return;
    copySelection();
    deleteSelection();
}

void EditorItem::pasteClipboard()
{
    if (!m_document)
        return;
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return;
    const QMimeData *mime = clipboard->mimeData();
    const QString clipboardText = clipboard->text();
    if (mime && mime->hasFormat(TableCellsMime)
        && tableEditingAvailable()) {
        const QVector<QStringList> grid = decodeTableGrid(
                mime->data(TableCellsMime));
        if (tableGridHasText(grid)) {
            const QStringList rawLines = gridRowsFromText(clipboardText);
            const QStringList tableLines = !findMarkdownTables(rawLines).isEmpty()
                    ? rawLines : formattedTableLinesFromGrid(grid);
            if (insertTableBlock(tableLines))
                return;
        }
    }
    if (mime && mime->hasUrls()) {
        QStringList imagePaths;
        QStringList notePaths;
        for (const QUrl &url : mime->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString path = QDir::cleanPath(QFileInfo(url.toLocalFile()).absoluteFilePath());
            if (ImageUtils::isImageName(path))
                imagePaths.append(path);
            else if (path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                notePaths.append(path);
        }
        if (!imagePaths.isEmpty()) {
            emit imageFilesPasted(imagePaths);
            return;
        }
        if (!notePaths.isEmpty() && m_notes && m_document && !m_notes->vaultRoot().isEmpty()) {
            QString currentRel = m_notes->relativePath(m_document->filePath());
            if (currentRel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                currentRel.chop(3);
            QStringList links;
            for (const QString &path : notePaths) {
                QString rel = m_notes->relativePath(path);
                if (rel.isEmpty())
                    continue;
                if (rel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                    rel.chop(3);
                if (rel.isEmpty() || rel == currentRel)
                    continue;
                links.append(QStringLiteral("[[") + rel + QStringLiteral("]]"));
            }
            if (!links.isEmpty()) {
                replaceSelection(links.join(QLatin1Char('\n')));
                return;
            }
        }
    }
    if (mime && mime->hasImage()) {
        const QImage image = clipboard->image();
        if (!image.isNull()) {
            emit clipboardImagePasteRequested();
            return;
        }
    }
    if (clipboardText.length() > 0) {
        replaceSelection(clipboardText);
        return;
    }
    const QImage image = clipboard->image();
    if (!image.isNull())
        emit clipboardImagePasteRequested();
}

void EditorItem::selectWordAt(qint64 pos)
{
    if (!m_document)
        return;
    const qint64 length = m_document->length();
    pos = qBound<qint64>(0, pos, length);
    const auto isWordChar = [this](qint64 offset) {
        const QString ch = m_document->slice(offset, 1);
        if (ch.isEmpty())
            return false;
        const QChar c = ch.at(0);
        return c.isLetterOrNumber() || c == QLatin1Char('_');
    };
    qint64 start = pos;
    qint64 end = pos;
    if (start < length && !isWordChar(start) && start > 0 && isWordChar(start - 1))
        --start;
    while (start > 0 && isWordChar(start - 1))
        --start;
    while (end < length && isWordChar(end))
        ++end;
    if (start == end) {
        end = nextCharacter(pos);
        start = pos;
    }
    m_anchor = start;
    m_cursor = end;
    m_preedit.clear();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
}

void EditorItem::keyPressEvent(QKeyEvent *event)
{
    if (!m_document) {
        event->ignore();
        return;
    }

    const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);
    const bool ctrl = event->modifiers().testFlag(Qt::ControlModifier);
    const bool alt = event->modifiers().testFlag(Qt::AltModifier);
    const bool meta = event->modifiers().testFlag(Qt::MetaModifier);
    const qint64 length = m_document->length();
    const int line = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(line);
    const qint64 lineEnd = m_document->lineEnd(line);

    if (m_tableSelectionActive) {
        const int key = event->key();
        const bool modifierOnly = key == Qt::Key_Control || key == Qt::Key_Shift
                || key == Qt::Key_Alt || key == Qt::Key_Meta || key == Qt::Key_AltGr;
        const bool keepForClipboard = ctrl
                && (key == Qt::Key_C || key == Qt::Key_X || key == Qt::Key_V);
        const bool keepForDelete = key == Qt::Key_Backspace || key == Qt::Key_Delete;
        if (!modifierOnly && !keepForClipboard && !keepForDelete)
            clearTableSelection();
    }

    if (!ctrl && !alt && !meta
        && (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab
            || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter
            || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        if (handleTableNavigation(event->key(), shift)) {
            event->accept();
            return;
        }
    }

    if (m_completionActive) {
        if (event->key() == Qt::Key_Escape) {
            m_completionActive = false;
            m_completionSuppressed = true;
            emit completionDismissed();
            emit completionChanged();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Up) {
            emit completionNavigate(event->key() == Qt::Key_Up ? -1 : 1);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter
            || event->key() == Qt::Key_Tab) {
            emit completionAccept();
            event->accept();
            return;
        }
    }

    switch (event->key()) {
    case Qt::Key_Z:
        if (ctrl) {
            m_suppressAutoEnsure = true;
            if (shift)
                m_document->redo();
            else
                m_document->undo();
            m_suppressAutoEnsure = false;
            m_preedit.clear();
            m_cursor = qBound<qint64>(0, m_cursor, m_document->length());
            m_anchor = qBound<qint64>(0, m_anchor, m_document->length());
            ensureCursorVisible();
            updateCursorMetrics();
            restartBlink();
            event->accept();
            return;
        }
        break;
    case Qt::Key_Y:
        if (ctrl) {
            m_suppressAutoEnsure = true;
            m_document->redo();
            m_suppressAutoEnsure = false;
            m_preedit.clear();
            m_cursor = qBound<qint64>(0, m_cursor, m_document->length());
            m_anchor = qBound<qint64>(0, m_anchor, m_document->length());
            ensureCursorVisible();
            updateCursorMetrics();
            restartBlink();
            event->accept();
            return;
        }
        break;
    case Qt::Key_A:
        if (ctrl) {
            m_anchor = 0;
            m_cursor = length;
            m_preedit.clear();
            ensureCursorVisible();
            updateCursorMetrics();
            restartBlink();
            event->accept();
            return;
        }
        break;
    case Qt::Key_C:
        if (ctrl) {
            if (!copyTableSelection())
                copySelection();
            event->accept();
            return;
        }
        break;
    case Qt::Key_X:
        if (ctrl) {
            if (!cutTableSelection())
                cutSelection();
            event->accept();
            return;
        }
        break;
    case Qt::Key_V:
        if (ctrl) {
            if (!pasteTableSelection())
                pasteClipboard();
            event->accept();
            return;
        }
        break;
    case Qt::Key_S:
        if (ctrl) {
            emit saveRequested();
            event->accept();
            return;
        }
        break;
    case Qt::Key_Left:
        setCaret(ctrl ? wordLeft(m_cursor) : previousCharacter(m_cursor), shift);
        event->accept();
        return;
    case Qt::Key_Right:
        setCaret(ctrl ? wordRight(m_cursor) : nextCharacter(m_cursor), shift);
        event->accept();
        return;
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const int targetLine = qBound(0, line + (event->key() == Qt::Key_Up ? -1 : 1),
                                      m_document->lineCount() - 1);
        const qint64 column = m_cursor - lineStart;
        const qint64 targetStart = m_document->lineStart(targetLine);
        const qint64 targetLength = m_document->lineEnd(targetLine) - targetStart;
        setCaret(targetStart + qMin(column, targetLength), shift);
        event->accept();
        return;
    }
    case Qt::Key_PageUp:
    case Qt::Key_PageDown: {
        const int pageLines = qMax(1, static_cast<int>(height() / m_lineHeight) - 1);
        const int targetLine = qBound(0, line + (event->key() == Qt::Key_PageUp ? -pageLines : pageLines),
                                      m_document->lineCount() - 1);
        const qint64 column = m_cursor - lineStart;
        const qint64 targetStart = m_document->lineStart(targetLine);
        const qint64 targetLength = m_document->lineEnd(targetLine) - targetStart;
        setCaret(targetStart + qMin(column, targetLength), shift);
        event->accept();
        return;
    }
    case Qt::Key_Home:
        setCaret(ctrl ? 0 : lineStart, shift);
        event->accept();
        return;
    case Qt::Key_End:
        setCaret(ctrl ? length : lineEnd, shift);
        event->accept();
        return;
    case Qt::Key_Backspace:
        if (m_tableSelectionActive) {
            deleteTableSelection();
            event->accept();
            return;
        }
        if (selectionStart() != selectionEnd()) {
            deleteSelection();
        } else if (tableDeletionAction(true) == 0) {
            // Editing stays inside the active cell; table syntax is protected.
        } else if (m_cursor > 0) {
            const qint64 previous = previousCharacter(m_cursor);
            m_completionSuppressed = false;
            m_suppressAutoEnsure = true;
            m_document->edit(previous, m_cursor - previous, QString());
            m_suppressAutoEnsure = false;
            m_cursor = previous;
            m_anchor = previous;
            m_preedit.clear();
            ensureCursorVisible();
            updateCursorMetrics();
            restartBlink();
        }
        event->accept();
        return;
    case Qt::Key_Delete:
        if (m_tableSelectionActive) {
            deleteTableSelection();
            event->accept();
            return;
        }
        if (selectionStart() != selectionEnd()) {
            deleteSelection();
        } else if (tableDeletionAction(false) == 0) {
            // Editing stays inside the active cell; table syntax is protected.
        } else if (m_cursor < length) {
            const qint64 next = nextCharacter(m_cursor);
            m_completionSuppressed = false;
            m_suppressAutoEnsure = true;
            m_document->edit(m_cursor, next - m_cursor, QString());
            m_suppressAutoEnsure = false;
            m_preedit.clear();
            ensureCursorVisible();
            updateCursorMetrics();
            restartBlink();
        }
        event->accept();
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        replaceSelection(QStringLiteral("\n"));
        event->accept();
        return;
    case Qt::Key_Tab:
        if (!shift) {
            replaceSelection(QString(TabWidth, QLatin1Char(' ')));
            event->accept();
            return;
        }
        break;
    default:
        break;
    }

    if (!ctrl && !alt && !meta && event->key() != Qt::Key_Escape) {
        const QString text = event->text();
        if (!text.isEmpty() && text.at(0).isPrint()) {
            replaceSelection(text);
            event->accept();
            return;
        }
    }
    event->ignore();
}

void EditorItem::mousePressEvent(QMouseEvent *event)
{
    if (!m_document || (event->button() != Qt::LeftButton && event->button() != Qt::RightButton)) {
        event->ignore();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    m_tableDragActive = false;
    if (event->button() == Qt::LeftButton)
        clearTableSelection();
    bool previewRendered = false;
    int clickLine = 0;
    if (previewActive() && m_markdownPreview) {
        m_markdownPreview->ensureParsed();
        if (markdownUsable()) {
            const qreal contentY = event->position().y() - topPadding() + m_scrollY;
            clickLine = lineAtContentY(contentY);
            previewRendered = lineRenderedNow(clickLine, activeMarkdownBlocks());
        }
    }
    if (event->button() == Qt::RightButton) {
        if (tableEditingAvailable()) {
            emit contextMenuRequested(event->position().x(), event->position().y());
            event->accept();
        } else {
            event->ignore();
        }
        return;
    }
    if (previewRendered) {
        ContextImage ctx;
        bool onHandle = false;
        QString action;
        if (imageHitAt(event->position(), &ctx, &onHandle, &action)) {
            m_contextImage = ctx;
            if (action == QStringLiteral("find")) {
                emit brokenImageFindRequested();
                event->accept();
                return;
            }
            if (action == QStringLiteral("fix")) {
                emit brokenImageFixRequested();
                event->accept();
                return;
            }
            if (onHandle && ctx.canResize) {
                m_resize = ResizeState();
                m_resize.active = true;
                m_resize.line = ctx.line;
                m_resize.sourceStart = ctx.sourceStart;
                m_resize.sourceLength = ctx.sourceLength;
                m_resize.kind = ctx.kind;
                m_resize.linkText = ctx.linkText;
                m_resize.startMouseX = event->position().x();
                m_resize.startWidth = qMax<qreal>(24.0, ctx.width);
                m_resize.startHeight = qMax<qreal>(24.0, ctx.height);
                m_resize.width = qRound(m_resize.startWidth);
                m_resize.height = 0;
                m_dragging = false;
                event->accept();
                return;
            }
        }
    }
    if (previewRendered && tryOpenMarkdownLink(clickLine, event->position())) {
        event->accept();
        return;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)
        && !previewRendered && tryOpenRawNoteLink(clickLine, event->position())) {
        event->accept();
        return;
    }
    if (previewRendered && tryToggleMarkdownTask(clickLine, event->position())) {
        event->accept();
        return;
    }
    if (previewRendered && tableEditingAvailable() && m_markdownPreview
        && clickLine >= 0 && clickLine < m_markdownPreview->lineCount()) {
        const MarkdownLine &ml = m_markdownPreview->line(clickLine);
        if (ml.blockIndex >= 0) {
            const MarkdownBlock &block = m_markdownPreview->block(ml.blockIndex);
            if (block.kind == MarkdownBlockKind::Table) {
                int cellRow = 0;
                int cellCol = 0;
                if (tableCellAtPoint(event->position(), block.startLine, &cellRow, &cellCol)) {
                    m_tableDragActive = true;
                    m_tableDragStartLine = block.startLine;
                    m_tableDragEndLine = block.endLine;
                    m_tableDragAnchorRow = cellRow;
                    m_tableDragAnchorCol = cellCol;
                    m_tableDragStartPoint = event->position();
                }
            }
        }
    }
    const qint64 pos = positionAt(event->position());
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        setCaret(pos, true);
    } else {
        ensureLineLayout();
        const qreal oldTop = lineTopOffset(clickLine);
        const qreal oldScroll = m_scrollY;
        m_anchor = pos;
        m_cursor = pos;
        m_preedit.clear();
        invalidateLineLayoutIfActiveChanged();
        ensureLineLayout();
        const qreal newTop = lineTopOffset(clickLine);
        setScrollY(oldScroll + newTop - oldTop);
        ensureCursorVisible();
        updateCursorMetrics();
        restartBlink();
        update();
    }
    m_dragging = true;
    event->accept();
}

void EditorItem::mouseMoveEvent(QMouseEvent *event)
{
    if (m_tableDragActive && (event->buttons() & Qt::LeftButton) && m_document) {
        if ((event->position() - m_tableDragStartPoint).manhattanLength() >= 5.0
            && m_tableDragStartLine >= 0) {
            int row = 0;
            int col = 0;
            if (tableCellAtPoint(event->position(), m_tableDragStartLine, &row, &col)) {
                const bool changed = !m_tableSelectionActive
                        || m_tableSelectionStartLine != m_tableDragStartLine
                        || m_tableSelectionEndLine != m_tableDragEndLine
                        || m_tableSelectionAnchorRow != m_tableDragAnchorRow
                        || m_tableSelectionAnchorCol != m_tableDragAnchorCol
                        || m_tableSelectionFocusRow != row
                        || m_tableSelectionFocusCol != col;
                if (changed) {
                    m_tableSelectionActive = true;
                    m_tableSelectionStartLine = m_tableDragStartLine;
                    m_tableSelectionEndLine = m_tableDragEndLine;
                    m_tableSelectionAnchorRow = m_tableDragAnchorRow;
                    m_tableSelectionAnchorCol = m_tableDragAnchorCol;
                    m_tableSelectionFocusRow = row;
                    m_tableSelectionFocusCol = col;
                    m_preedit.clear();
                    updateCursorMetrics();
                    restartBlink();
                    update();
                }
            }
        }
        event->accept();
        return;
    }
    if (m_resize.active && (event->buttons() & Qt::LeftButton)) {
        const qreal delta = event->position().x() - m_resize.startMouseX;
        const int newWidth = qBound(24, qRound(m_resize.startWidth + delta),
                                    ImageUtils::MaxDisplaySide);
        if (newWidth != m_resize.width) {
            m_resize.width = newWidth;
            m_resize.height = 0;
            invalidateLineLayout();
            update();
        }
        event->accept();
        return;
    }
    if (m_dragging && (event->buttons() & Qt::LeftButton) && m_document) {
        m_cursor = positionAt(event->position());
        m_preedit.clear();
        ensureCursorVisible();
        updateCursorMetrics();
        restartBlink();
        update();
        event->accept();
        return;
    }
    event->ignore();
}

void EditorItem::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (m_resize.active) {
            finishImageResize();
            event->accept();
            return;
        }
        m_tableDragActive = false;
        m_dragging = false;
        event->accept();
        return;
    }
    event->ignore();
}

void EditorItem::hoverMoveEvent(QHoverEvent *event)
{
    ContextImage ctx;
    bool onHandle = false;
    QString action;
    const bool hit = imageHitAt(event->position(), &ctx, &onHandle, &action);
    const int hoverLine = hit && !ctx.error ? ctx.line : -1;
    const int hoverSource = hit && !ctx.error ? ctx.sourceStart : -1;
    if (hoverLine != m_hoverImageLine || hoverSource != m_hoverImageSourceStart) {
        m_hoverImageLine = hoverLine;
        m_hoverImageSourceStart = hoverSource;
        update();
    }
    const bool imageInteractive = hit && (onHandle || !action.isEmpty());
    setCursor(imageInteractive || markdownInteractiveAt(event->position())
                  ? Qt::PointingHandCursor : Qt::IBeamCursor);
    event->accept();
}

void EditorItem::hoverLeaveEvent(QHoverEvent *event)
{
    clearHoveredImage();
    setCursor(Qt::IBeamCursor);
    event->accept();
}

void EditorItem::clearHoveredImage()
{
    if (m_hoverImageLine < 0 && m_hoverImageSourceStart < 0)
        return;
    m_hoverImageLine = -1;
    m_hoverImageSourceStart = -1;
    update();
}

static bool dragMimeHasImage(const QMimeData *mime)
{
    if (!mime)
        return false;
    if (mime->hasImage())
        return true;
    for (const QString &format : mime->formats()) {
        if (format.startsWith(QStringLiteral("image/"), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

void EditorItem::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData())
        return;
    bool acceptable = false;
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && ImageUtils::isImageName(url.toLocalFile())) {
                acceptable = true;
                break;
            }
        }
    }
    if (!acceptable && dragMimeHasImage(event->mimeData()))
        acceptable = true;
    if (acceptable)
        event->acceptProposedAction();
    else
        event->ignore();
}

void EditorItem::dragMoveEvent(QDragMoveEvent *event)
{
    if (!event->mimeData())
        return;
    bool acceptable = false;
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && ImageUtils::isImageName(url.toLocalFile())) {
                acceptable = true;
                break;
            }
        }
    }
    if (!acceptable && dragMimeHasImage(event->mimeData()))
        acceptable = true;
    if (acceptable)
        event->acceptProposedAction();
    else
        event->ignore();
}

void EditorItem::dropEvent(QDropEvent *event)
{
    if (!m_document || !event->mimeData()) {
        event->ignore();
        return;
    }
    const qint64 dropPos = positionAt(event->position());
    setCaret(dropPos, false);
    QStringList paths;
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString path = QDir::cleanPath(QFileInfo(url.toLocalFile()).absoluteFilePath());
            if (ImageUtils::isImageName(path))
                paths.append(path);
        }
    }
    if (!paths.isEmpty()) {
        emit imageFilesDropped(paths);
        event->acceptProposedAction();
        return;
    }
    if (dragMimeHasImage(event->mimeData())) {
        QImage image;
        const QVariant data = event->mimeData()->imageData();
        if (data.canConvert<QImage>())
            image = qvariant_cast<QImage>(data);
        if (image.isNull() && event->mimeData()->hasFormat(QStringLiteral("image/png")))
            image.loadFromData(event->mimeData()->data(QStringLiteral("image/png")), "PNG");
        if (!image.isNull()) {
            const qint64 pixels = static_cast<qint64>(image.width()) * image.height();
            if (pixels > 0 && pixels <= ImageUtils::MaxDecodePixels) {
                QByteArray png;
                QBuffer buffer(&png);
                if (buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG")) {
                    buffer.close();
                    emit imageBytesDropped(QString::fromLatin1(png.toBase64()),
                                           QStringLiteral("image.png"), QStringLiteral("png"));
                    event->acceptProposedAction();
                    return;
                }
            }
        }
    }
    event->ignore();
}

void EditorItem::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (!m_document || event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    bool previewRendered = false;
    int clickLine = 0;
    if (previewActive() && m_markdownPreview) {
        m_markdownPreview->ensureParsed();
        if (markdownUsable()) {
            const qreal contentY = event->position().y() - topPadding() + m_scrollY;
            clickLine = lineAtContentY(contentY);
            previewRendered = lineRenderedNow(clickLine, activeMarkdownBlocks());
        }
    }
    if (previewRendered) {
        if (tryOpenMarkdownLink(clickLine, event->position())) {
            event->accept();
            return;
        }
        if (tryToggleMarkdownTask(clickLine, event->position())) {
            event->accept();
            return;
        }
    }
    selectWordAt(positionAt(event->position()));
    event->accept();
}

void EditorItem::wheelEvent(QWheelEvent *event)
{
    if (!m_document) {
        event->ignore();
        return;
    }
    QPoint delta = event->angleDelta();
    qreal amount = static_cast<qreal>(delta.y()) / 120.0;
    if (qFuzzyIsNull(amount))
        amount = static_cast<qreal>(event->pixelDelta().y()) / m_lineHeight;
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        m_xOffset = qMax<qreal>(0.0, m_xOffset - amount * m_fontPixelSize * 3.0);
        emit caretRectChanged();
        update();
    } else {
        setScrollY(m_scrollY - amount * m_lineHeight * 3.0);
    }
    event->accept();
}

void EditorItem::focusInEvent(QFocusEvent *event)
{
    QQuickPaintedItem::focusInEvent(event);
    restartBlink();
}

void EditorItem::focusOutEvent(QFocusEvent *event)
{
    m_blinkTimer.stop();
    const bool wasVisible = m_caretVisible;
    m_caretVisible = false;
    if (wasVisible)
        emit caretVisibleChanged();
    m_preedit.clear();
    update();
    QQuickPaintedItem::focusOutEvent(event);
}

void EditorItem::inputMethodEvent(QInputMethodEvent *event)
{
    if (!m_document) {
        event->ignore();
        return;
    }
    if (!event->commitString().isEmpty()) {
        m_preedit.clear();
        replaceSelection(event->commitString());
    } else {
        m_preedit = event->preeditString();
        restartBlink();
        update();
    }
    event->accept();
}

QVariant EditorItem::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle: {
        const QPointF point = cursorPoint();
        const qreal preeditWidth = m_preedit.isEmpty()
                                       ? 0.0
                                       : QFontMetricsF(m_font).horizontalAdvance(m_preedit);
        return QRectF(point.x() + preeditWidth, point.y(), 2.0, m_lineHeight);
    }
    case Qt::ImFont:
        return m_font;
    default:
        return QQuickPaintedItem::inputMethodQuery(query);
    }
}

QColor EditorItem::colorForToken(int kind) const
{
    const TokenKind tokenKind = static_cast<TokenKind>(kind);
    if (tokenKind == TokenKind::Default)
        return m_foregroundColor;
    const auto it = m_syntaxColors.constFind(tokenKindName(tokenKind));
    if (it != m_syntaxColors.constEnd() && it.value().isValid())
        return it.value();
    return m_foregroundColor;
}

void EditorItem::drawLine(QPainter *painter, int line, qint64 selStart, qint64 selEnd)
{
    if (!m_document)
        return;

    painter->setFont(m_font);
    const QString lineText = m_document->lineText(line);
    const QString display = displayLine(lineText);
    const qint64 lineStart = m_document->lineStart(line);
    const qint64 lineEnd = m_document->lineEnd(line);
    const qint64 nextStart = line + 1 < m_document->lineCount() ? m_document->lineStart(line + 1)
                                                                 : m_document->length();
    const QFontMetricsF metrics(m_font);
    const qreal x0 = textLeft() - m_xOffset;
    const qreal lineTop = lineY(line);
    const qreal spaceWidth = metrics.horizontalAdvance(QStringLiteral(" "));
    const QVector<QPair<int, int>> rows = rawLineWraps()
            ? rawRowsForLine(line)
            : QVector<QPair<int, int>>{qMakePair(0, display.size())};
    QVector<qreal> prefix(display.size() + 1, 0.0);
    for (int i = 0; i < display.size(); ++i)
        prefix[i + 1] = prefix[i] + metrics.horizontalAdvance(display.at(i));

    struct Highlight {
        int start = 0;
        int end = 0;
        int color = 0; // 0 selection, 1 match, 2 current match
    };
    QVector<Highlight> highlights;
    if (m_search && m_search->active()) {
        const QVector<LiteralSearchScanner::Match> matches = m_search->matchesForLine(line);
        for (const LiteralSearchScanner::Match &match : matches) {
            const qint64 from = qMax(match.start, lineStart);
            const qint64 to = qMin(match.start + match.length, lineEnd);
            if (to <= from)
                continue;
            const qint64 fromCol = qBound<qint64>(0, from - lineStart, lineText.size());
            const qint64 toCol = qBound<qint64>(fromCol, to - lineStart, lineText.size());
            Highlight h;
            h.start = static_cast<int>(displayColumn(lineText, fromCol));
            h.end = static_cast<int>(displayColumn(lineText, toCol));
            const bool current = m_search->hasCurrentMatch()
                                 && m_search->currentStart() == match.start
                                 && m_search->currentLength() == match.length;
            h.color = current ? 2 : 1;
            highlights.append(h);
        }
    }
    if (selEnd > selStart && selEnd > lineStart && selStart < nextStart) {
        const qint64 from = qMax(selStart, lineStart);
        const qint64 to = qMin(selEnd, nextStart);
        const qint64 fromCol = qBound<qint64>(0, from - lineStart, lineText.size());
        const qint64 toCol = qBound<qint64>(0, qMin(to, lineEnd) - lineStart, lineText.size());
        Highlight h;
        h.start = static_cast<int>(displayColumn(lineText, fromCol));
        h.end = static_cast<int>(displayColumn(lineText, toCol));
        if (to > lineEnd && h.end == h.start)
            h.end = h.start + 1;
        h.color = 0;
        highlights.prepend(h);
    }

    struct Segment {
        int start = 0;
        int end = 0;
        QColor color;
    };
    QVector<Segment> segments;
    QVector<Token> tokens;
    if (m_highlighter)
        tokens = m_highlighter->tokensForLine(line);
    const auto addSegment = [&](int sourceStart, int sourceEnd, const QColor &color) {
        const int s = qBound(0, sourceStart, lineText.size());
        const int e = qBound(s, sourceEnd, lineText.size());
        if (e <= s)
            return;
        Segment seg;
        seg.start = static_cast<int>(displayColumn(lineText, s));
        seg.end = static_cast<int>(displayColumn(lineText, e));
        seg.color = color;
        if (seg.end > seg.start)
            segments.append(seg);
    };
    if (tokens.isEmpty()) {
        addSegment(0, lineText.size(), m_foregroundColor);
    } else {
        int sourcePos = 0;
        for (const Token &token : tokens) {
            const int tokenStart = qBound(0, token.start, lineText.size());
            const int tokenEnd = qBound(tokenStart, token.start + token.length, lineText.size());
            if (tokenStart > sourcePos)
                addSegment(sourcePos, tokenStart, m_foregroundColor);
            if (tokenEnd > tokenStart)
                addSegment(tokenStart, tokenEnd, colorForToken(static_cast<int>(token.kind)));
            sourcePos = qMax(sourcePos, tokenEnd);
        }
        if (sourcePos < lineText.size())
            addSegment(sourcePos, lineText.size(), m_foregroundColor);
    }

    for (int r = 0; r < rows.size(); ++r) {
        const int rowStart = rows.at(r).first;
        const int rowEnd = rows.at(r).second;
        const qreal y = lineTop + r * m_lineHeight;
        const qreal baseline = y + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
        const qreal rowOriginX = x0 - prefix.at(rowStart);
        for (const Highlight &h : highlights) {
            const int hs = qMax(rowStart, h.start);
            const int he = qMin(rowEnd, h.end);
            if (he <= hs)
                continue;
            const qreal left = rowOriginX + prefix.at(hs);
            qreal right = rowOriginX + prefix.at(he);
            if (h.color == 0 && h.end > rowEnd)
                right = qMax(right, left + spaceWidth);
            const QColor color = h.color == 2 ? m_currentMatchColor
                                : h.color == 1 ? m_matchColor : m_selectionColor;
            painter->fillRect(QRectF(left, y + 2.0, qMax<qreal>(2.0, right - left),
                                     m_lineHeight - 4.0), color);
        }
        for (const Segment &seg : segments) {
            const int ss = qMax(rowStart, seg.start);
            const int se = qMin(rowEnd, seg.end);
            if (se <= ss)
                continue;
            painter->setPen(seg.color);
            painter->drawText(QPointF(rowOriginX + prefix.at(ss),
                                      baseline),
                              display.mid(ss, se - ss));
        }
    }
}

bool EditorItem::lineRenderedNow(int line, const QSet<int> &activeBlocks) const
{
    if (!previewActive() || !m_markdownPreview || !m_markdownPreview->hasData())
        return false;
    if (line < 0 || line >= m_markdownPreview->lineCount())
        return false;
    const int bi = m_markdownPreview->blockForLine(line);
    if (bi < 0)
        return false;
    const MarkdownBlock &block = m_markdownPreview->block(bi);
    if (block.alwaysRaw)
        return false;
    if (activeBlocks.contains(bi)
        && !(block.kind == MarkdownBlockKind::Table && tableEditingAvailable())) {
        return false;
    }
    return true;
}

const QSet<int> &EditorItem::activeMarkdownBlocks() const
{
    if (m_activeBlocksValid && m_activeBlocksCursor == m_cursor
        && m_activeBlocksAnchor == m_anchor)
        return m_activeBlocksCache;
    m_activeBlocksCache.clear();
    m_activeBlocksCursor = m_cursor;
    m_activeBlocksAnchor = m_anchor;
    m_activeBlocksValid = true;
    if (m_document && m_markdownPreview) {
        const int cursorLine = m_document->lineForOffset(m_cursor);
        const qint64 start = selectionStart();
        const qint64 end = selectionEnd();
        const int minLine = m_document->lineForOffset(start);
        const int maxLine = m_document->lineForOffset(end);
        m_activeBlocksCache = m_markdownPreview->activeBlocks(cursorLine, minLine, maxLine,
                                                              end > start);
    }
    return m_activeBlocksCache;
}

void EditorItem::invalidateLineLayoutIfActiveChanged() const
{
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_document
                         && m_markdownPreview->lineCount() == m_document->lineCount();
    if (!preview) {
        if (!m_lineLayoutActiveBlocks.isEmpty())
            invalidateLineLayoutHeightsOnly();
        return;
    }
    if (activeMarkdownBlocks() != m_lineLayoutActiveBlocks)
        invalidateLineLayoutHeightsOnly();
}

qreal EditorItem::markdownCharWidth() const
{
    return m_markdownCharWidth;
}

QColor EditorItem::paletteRole(const QString &key, const QColor &fallback) const
{
    const auto it = m_paletteColors.constFind(key);
    if (it != m_paletteColors.constEnd() && it.value().isValid())
        return it.value();
    return fallback;
}

QColor EditorItem::previewRoleColor(int role) const
{
    switch (role) {
    case MdColorSecondary: return m_lineNumberColor;
    case MdColorAccent: return m_caretColor;
    case MdColorRed: return paletteRole(QStringLiteral("red"), m_foregroundColor);
    case MdColorYellow: return paletteRole(QStringLiteral("yellow"), m_foregroundColor);
    case MdColorOrange: return paletteRole(QStringLiteral("orange"), m_foregroundColor);
    case MdColorGreen: return paletteRole(QStringLiteral("green"), m_foregroundColor);
    case MdColorCyan: return paletteRole(QStringLiteral("cyan"), m_foregroundColor);
    case MdColorBlue: return paletteRole(QStringLiteral("blue"), m_foregroundColor);
    case MdColorMagenta: return paletteRole(QStringLiteral("magenta"), m_foregroundColor);
    case MdColorBright: return paletteRole(QStringLiteral("bright_foreground"), m_foregroundColor);
    case MdColorDefault:
    default: return m_foregroundColor;
    }
}

QFont EditorItem::markdownFont(const MarkdownRun &run, int headingLevel, bool forceBold) const
{
    QFont font = m_font;
    double scale = 1.0;
    if (headingLevel == 1)
        scale = 2.0;
    else if (headingLevel == 2)
        scale = 1.78;
    else if (headingLevel == 3)
        scale = 1.58;
    else if (headingLevel == 4)
        scale = 1.38;
    else if (headingLevel == 5)
        scale = 1.2;
    else if (headingLevel == 6)
        scale = 1.08;
    if (run.style & (MdStyleSub | MdStyleSup))
        scale *= 0.75;
    if (scale != 1.0)
        font.setPixelSize(qBound(8, static_cast<int>(qRound(m_fontPixelSize * scale)), 48));
    if (forceBold || (run.style & MdStyleBold))
        font.setBold(true);
    else if (headingLevel > 0)
        font.setWeight(QFont::DemiBold);
    font.setItalic((run.style & MdStyleItalic) != 0);
    font.setUnderline((run.style & MdStyleUnderline) != 0);
    font.setStrikeOut((run.style & MdStyleStrike) != 0);
    return font;
}

QColor EditorItem::markdownColor(const MarkdownRun &run, int headingLevel) const
{
    if (run.customColor.isValid())
        return run.customColor;
    if (run.tokenKind != 0)
        return colorForToken(run.tokenKind);
    if (run.color == MdColorDefault) {
        if (headingLevel > 0) {
            static const char *const roles[] = {
                "red", "orange", "yellow", "green", "cyan", "blue", "magenta"
            };
            const int index = qBound(0, headingLevel - 1, 6);
            return paletteRole(QString::fromLatin1(roles[index]),
                               paletteRole(QStringLiteral("bright_foreground"), m_foregroundColor));
        }
        if (run.style & MdStyleCode)
            return paletteRole(QStringLiteral("green"), m_foregroundColor);
        if (run.style & MdStyleBold)
            return paletteRole(QStringLiteral("bright_foreground"), m_foregroundColor);
        return m_foregroundColor;
    }
    return previewRoleColor(run.color);
}

EditorItem::MarkdownRunLayout EditorItem::layoutImageRun(const MarkdownRun &run, int lineIndex,
                                                         qreal maxWidth, bool requestImages) const
{
    MarkdownRunLayout item;
    item.image = true;
    item.imageWiki = run.imageKind == MarkdownImageKind::Wiki;
    item.imageTarget = run.imageTarget;
    item.requestedWidth = run.imageWidth;
    item.requestedHeight = run.imageHeight;
    item.sourceStart = run.sourceStart;
    item.sourceEnd = run.sourceEnd;
    item.imageWidth = 260.0;
    item.imageHeight = 80.0;

    QString errorKey = run.imageError;
    bool broken = false;
    bool canFind = false;
    bool canFix = false;
    ImageUtils::ImageRequest request;
    bool haveRequest = false;

    if (errorKey.isEmpty()) {
        if (run.imageKind == MarkdownImageKind::DataUri) {
            if (run.imageDataColumn < 0 || run.imageDataLength <= 0) {
                errorKey = QStringLiteral("image.error.invalid");
            } else if (run.imageDataLength > ImageUtils::MaxDataUriBase64Bytes) {
                errorKey = QStringLiteral("image.error.too_large_file");
            } else {
                const QString ext = ImageUtils::canonicalExtensionForMime(run.imageMime);
                if (ext.isEmpty()) {
                    errorKey = QStringLiteral("image.error.unsupported");
                } else {
                    const QString notePath = m_document ? m_document->filePath() : QString();
                    const QString key = ImageUtils::ImageRequest::dataKey(
                        notePath, run.imageDataColumn, run.imageDataLength, run.imageDataHash);
                    if (!m_imageCache) {
                        errorKey = QStringLiteral("image.error.memory");
                    } else if (!m_imageCache->hasKey(key)) {
                        if (!requestImages) {
                            item.imageLoading = true;
                        } else {
                            const qint64 lineStart = m_document ? m_document->lineStart(lineIndex) : 0;
                            const QString dataUri = m_document
                                ? m_document->slice(lineStart + run.imageDataColumn, run.imageDataLength)
                                : QString();
                            if (dataUri.isEmpty())
                                errorKey = QStringLiteral("image.error.invalid");
                            else {
                                request.kind = ImageUtils::ImageRequest::Kind::DataUri;
                                request.key = key;
                                request.dataUri = dataUri;
                                request.extension = ext;
                                haveRequest = true;
                            }
                        }
                    } else {
                        request.key = key;
                    }
                    if (errorKey.isEmpty() && m_imageCache && m_imageCache->hasKey(key)
                        && !haveRequest) {
                        const ImageUtils::ImageResult cached = m_imageCache->cachedResult(key);
                        if (cached.state == ImageUtils::ImageResult::State::Ready) {
                            item.imageData = cached.image;
                            item.naturalSize = cached.naturalSize;
                        } else if (cached.state == ImageUtils::ImageResult::State::Loading) {
                            item.imageLoading = true;
                        } else {
                            errorKey = cached.errorKey.isEmpty() ? QStringLiteral("image.error.invalid")
                                                                 : cached.errorKey;
                            item.imageErrorDetail = cached.errorDetail;
                        }
                    }
                }
            }
        } else if (m_notes && !m_notes->vaultRoot().isEmpty() && m_document) {
            const QString noteRel = m_notes->relativePath(m_document->filePath());
            const NoteIndex::ImageResolution resolution = m_notes->resolveImageLink(
                run.imageKind, run.imageTarget, noteRel);
            if (resolution.status == NoteIndex::ImageResolutionStatus::Ok) {
                request.kind = ImageUtils::ImageRequest::Kind::VaultFile;
                request.relPath = resolution.relPath;
                request.key = ImageUtils::ImageRequest::vaultKey(resolution.relPath);
                request.extension = ImageUtils::canonicalExtensionForName(resolution.relPath);
                haveRequest = true;
            } else {
                errorKey = resolution.errorKey.isEmpty() ? QStringLiteral("image.error.not_found")
                                                         : resolution.errorKey;
                broken = resolution.status == NoteIndex::ImageResolutionStatus::NotFound
                         || resolution.status == NoteIndex::ImageResolutionStatus::Ambiguous;
                canFind = broken;
                canFix = broken || resolution.status == NoteIndex::ImageResolutionStatus::Invalid;
            }
        } else if (m_document) {
            const ImageUtils::SingleImageResolution resolved = ImageUtils::resolveSingleImagePath(
                m_document->filePath(), run.imageTarget,
                run.imageKind == MarkdownImageKind::Markdown);
            if (!resolved.ok) {
                errorKey = resolved.errorKey;
                broken = errorKey == QStringLiteral("image.error.not_found");
            } else {
                request.kind = ImageUtils::ImageRequest::Kind::SingleFile;
                request.absPath = resolved.absPath;
                request.key = ImageUtils::ImageRequest::fileKey(resolved.absPath);
                request.extension = ImageUtils::canonicalExtensionForName(resolved.absPath);
                haveRequest = true;
            }
        } else {
            errorKey = QStringLiteral("image.error.not_found");
            broken = true;
        }
    }

    if (errorKey.isEmpty() && haveRequest && m_imageCache) {
        if (requestImages) {
            const ImageUtils::ImageResult result = m_imageCache->request(request);
            if (result.state == ImageUtils::ImageResult::State::Ready) {
                item.imageData = result.image;
                item.naturalSize = result.naturalSize;
            } else if (result.state == ImageUtils::ImageResult::State::Loading) {
                item.imageLoading = true;
            } else {
                errorKey = result.errorKey.isEmpty() ? QStringLiteral("image.error.invalid")
                                                     : result.errorKey;
                item.imageErrorDetail = result.errorDetail;
            }
        } else {
            const ImageUtils::ImageResult cached = m_imageCache->cachedResult(request.key);
            if (m_imageCache->hasKey(request.key)
                && cached.state == ImageUtils::ImageResult::State::Ready) {
                item.imageData = cached.image;
                item.naturalSize = cached.naturalSize;
            } else if (m_imageCache->hasKey(request.key)
                       && cached.state == ImageUtils::ImageResult::State::Error) {
                errorKey = cached.errorKey.isEmpty() ? QStringLiteral("image.error.invalid")
                                                     : cached.errorKey;
                item.imageErrorDetail = cached.errorDetail;
            } else {
                item.imageLoading = true;
            }
        }
    } else if (errorKey.isEmpty() && !m_imageCache) {
        errorKey = QStringLiteral("image.error.memory");
    }

    if (!errorKey.isEmpty()) {
        item.imageErrorKey = errorKey;
        item.imageBroken = broken;
        item.imageCanFind = canFind;
        item.imageCanFix = canFix;
        item.imageInvalid = true;
        item.imageWidth = qMin<qreal>(280.0, maxWidth > 0 ? maxWidth : 280.0);
        item.imageHeight = (canFind || canFix) ? 86.0 : 58.0;
        return item;
    }

    int reqW = run.imageWidth;
    int reqH = run.imageHeight;
    if (m_resize.active && m_resize.line == lineIndex
        && m_resize.sourceStart == run.sourceStart
        && m_resize.kind == run.imageKind) {
        reqW = m_resize.width;
        reqH = 0;
    }
    item.requestedWidth = reqW;
    item.requestedHeight = reqH;
    if (item.imageData.isNull() && item.imageLoading) {
        const qreal width = reqW > 0 ? qMin<qreal>(reqW, maxWidth > 0 ? maxWidth : reqW) : 240.0;
        const qreal height = reqW > 0 && reqH > 0 ? qMax<qreal>(24.0, width * reqH / reqW)
                                                 : (reqW > 0 ? width * 0.6 : 140.0);
        item.imageWidth = qMax<qreal>(24.0, width);
        item.imageHeight = qMax<qreal>(24.0, height);
        return item;
    }
    QSize natural = item.naturalSize;
    if (!natural.isValid() || natural.width() <= 0 || natural.height() <= 0)
        natural = item.imageData.size();
    QSize display = ImageUtils::fittedDisplaySize(natural, reqW, reqH);
    if (!display.isValid() || display.width() <= 0 || display.height() <= 0)
        display = QSize(64, 64);
    if (maxWidth > 0 && display.width() > maxWidth) {
        display.setHeight(qMax(1, qRound(display.height() * maxWidth / display.width())));
        display.setWidth(qMax(1, qRound(maxWidth)));
    }
    item.imageWidth = display.width();
    item.imageHeight = display.height();
    return item;
}

QVector<EditorItem::MarkdownRunLayout> EditorItem::layoutMarkdownRuns(
    const MarkdownLine &line, int lineIndex, qreal startX, bool forceBold,
    bool requestImages) const
{
    QVector<MarkdownRunLayout> layouts;
    layouts.reserve(line.runs.size());
    qreal total = 0.0;
    const qreal available = qMax<qreal>(80.0, width() - textLeft() - rightPadding());
    for (int i = 0; i < line.runs.size(); ++i) {
        const MarkdownRun &run = line.runs.at(i);
        MarkdownRunLayout item;
        item.runIndex = i;
        item.font = markdownFont(run, line.headingLevel, forceBold);
        item.sourceStart = run.sourceStart;
        item.sourceEnd = run.sourceEnd;
        if (run.imageKind != MarkdownImageKind::None) {
            item = layoutImageRun(run, lineIndex, available, requestImages);
            item.runIndex = i;
            item.font = markdownFont(run, line.headingLevel, forceBold);
        } else if (run.style & MdStyleEmbed) {
            item.embed = true;
            item.embedTarget = run.url.isEmpty() ? run.text : run.url;
            if (m_notes && m_document)
                item.embedExcerpt = m_notes->embedExcerptForTarget(run.url, m_document->filePath());
            const QFontMetricsF metrics(item.font);
            item.embedTargetWidth = metrics.horizontalAdvance(item.embedTarget);
            item.embedExcerptWidth = item.embedExcerpt.isEmpty()
                                         ? 0.0
                                         : metrics.horizontalAdvance(item.embedExcerpt);
            item.width = 18.0 + item.embedTargetWidth
                         + (item.embedExcerpt.isEmpty() ? 0.0 : 10.0 + item.embedExcerptWidth) + 6.0;
        } else {
            item.text = run.text;
            item.width = QFontMetricsF(item.font).horizontalAdvance(run.text);
        }
        item.x = total;
        total += item.width;
        layouts.append(item);
    }
    qreal offset = startX;
    if (line.align == 1) {
        const qreal available = qMax<qreal>(0.0, width() - textLeft() - rightPadding());
        offset = textLeft() - m_xOffset + (available - total) / 2.0;
    } else if (line.align == 2) {
        offset = width() - rightPadding() - total;
    }
    for (MarkdownRunLayout &item : layouts)
        item.x += offset;
    return layouts;
}

QVector<EditorItem::MarkdownRowLayout> EditorItem::layoutMarkdownRows(
    const MarkdownLine &line, int lineIndex, qreal startX, qreal availableWidth, bool forceBold,
    bool requestImages) const
{
    QVector<MarkdownRowLayout> rows;
    rows.append(MarkdownRowLayout());
    const qreal maxWidth = qMax<qreal>(40.0, availableWidth);

    auto appendItem = [&](MarkdownRunLayout item) {
        item.x = rows.last().width;
        rows.last().width += item.width;
        if (item.image)
            rows.last().height = qMax(rows.last().height, item.imageHeight + 4.0);
        rows.last().layouts.append(item);
    };

    for (int i = 0; i < line.runs.size(); ++i) {
        const MarkdownRun &run = line.runs.at(i);
        const QFont font = markdownFont(run, line.headingLevel, forceBold);
        if (run.imageKind != MarkdownImageKind::None) {
            MarkdownRunLayout item = layoutImageRun(run, lineIndex, maxWidth, requestImages);
            item.runIndex = i;
            item.font = font;
            item.width = item.imageWidth;
            if (rows.last().width > 0.0 && rows.last().width + item.width > maxWidth)
                rows.append(MarkdownRowLayout());
            appendItem(item);
            continue;
        }
        if (run.style & MdStyleEmbed) {
            MarkdownRunLayout item;
            item.runIndex = i;
            item.font = font;
            item.sourceStart = run.sourceStart;
            item.sourceEnd = run.sourceEnd;
            item.embed = true;
            item.embedTarget = run.url.isEmpty() ? run.text : run.url;
            if (m_notes && m_document)
                item.embedExcerpt = m_notes->embedExcerptForTarget(run.url, m_document->filePath());
            const QFontMetricsF metrics(font);
            item.embedTargetWidth = metrics.horizontalAdvance(item.embedTarget);
            item.embedExcerptWidth = item.embedExcerpt.isEmpty()
                                         ? 0.0
                                         : metrics.horizontalAdvance(item.embedExcerpt);
            item.width = 18.0 + item.embedTargetWidth
                         + (item.embedExcerpt.isEmpty() ? 0.0 : 10.0 + item.embedExcerptWidth) + 6.0;
            if (rows.last().width > 0.0 && rows.last().width + item.width > maxWidth)
                rows.append(MarkdownRowLayout());
            appendItem(item);
            continue;
        }
        if (run.text.isEmpty())
            continue;
        const QFontMetricsF metrics(font);
        auto appendPiece = [&](int localStart, const QString &text) {
            if (text.isEmpty())
                return;
            MarkdownRunLayout item;
            item.runIndex = i;
            item.font = font;
            item.text = text;
            item.width = metrics.horizontalAdvance(text);
            item.sourceStart = run.sourceStart >= 0 ? run.sourceStart + localStart : -1;
            item.sourceEnd = item.sourceStart >= 0 ? item.sourceStart + text.size() : -1;
            if (rows.last().width > 0.0 && rows.last().width + item.width > maxWidth) {
                rows.append(MarkdownRowLayout());
                item.x = 0.0;
            } else {
                item.x = rows.last().width;
            }
            rows.last().width += item.width;
            rows.last().layouts.append(item);
        };

        int pos = 0;
        while (pos < run.text.size()) {
            const bool isSpace = run.text.at(pos).isSpace();
            int end = pos + 1;
            while (end < run.text.size() && run.text.at(end).isSpace() == isSpace)
                ++end;
            const QString token = run.text.mid(pos, end - pos);
            if (isSpace) {
                if (rows.last().width > 0.0 && rows.last().width + metrics.horizontalAdvance(token) <= maxWidth)
                    appendPiece(pos, token);
                pos = end;
                continue;
            }
            const qreal tokenWidth = metrics.horizontalAdvance(token);
            if (rows.last().width > 0.0 && rows.last().width + tokenWidth > maxWidth)
                rows.append(MarkdownRowLayout());
            if (rows.last().width == 0.0 && tokenWidth > maxWidth) {
                QString part;
                int partStart = pos;
                qreal partWidth = 0.0;
                for (int ci = 0; ci < token.size(); ++ci) {
                    const QChar ch = token.at(ci);
                    const qreal charWidth = metrics.horizontalAdvance(ch);
                    if (!part.isEmpty() && partWidth + charWidth > maxWidth) {
                        appendPiece(partStart, part);
                        part.clear();
                        partWidth = 0.0;
                        rows.append(MarkdownRowLayout());
                        partStart = pos + ci;
                    }
                    if (part.isEmpty())
                        partStart = pos + ci;
                    part.append(ch);
                    partWidth += charWidth;
                }
                if (!part.isEmpty())
                    appendPiece(partStart, part);
            } else {
                appendPiece(pos, token);
            }
            pos = end;
        }
    }

    for (MarkdownRowLayout &row : rows) {
        qreal offset = startX;
        if (line.align == 1)
            offset += qMax<qreal>(0.0, (maxWidth - row.width) / 2.0);
        else if (line.align == 2)
            offset += qMax<qreal>(0.0, maxWidth - row.width);
        if (!qFuzzyIsNull(offset))
            for (MarkdownRunLayout &item : row.layouts)
                item.x += offset;
    }
    return rows;
}

void EditorItem::paintMarkdownRuns(QPainter *painter, int lineIndex, const MarkdownLine &line,
                                   const QVector<MarkdownRun> &runs,
                                   const QVector<MarkdownRunLayout> &layouts,
                                   qreal y, qreal rowHeight, bool forceBold) const
{
    Q_UNUSED(forceBold);
    QVector<LiteralSearchScanner::Match> matches;
    if (m_search && m_search->active())
        matches = m_search->matchesForLine(lineIndex);
    for (const MarkdownRunLayout &layout : layouts) {
        if (layout.runIndex < 0 || layout.runIndex >= runs.size())
            continue;
        const MarkdownRun &run = runs.at(layout.runIndex);
        const QColor color = markdownColor(run, line.headingLevel);
        if (layout.image) {
            drawImageLayout(painter, layout, layout.x, y, rowHeight, lineIndex);
            continue;
        }
        if (layout.embed) {
            const QColor accent = paletteRole(QStringLiteral("accent"), m_caretColor);
            painter->fillRect(QRectF(layout.x, y + 2.0, layout.width, rowHeight - 4.0),
                              QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.10));
            painter->save();
            painter->setPen(QPen(accent, 1.3));
            painter->setBrush(Qt::NoBrush);
            const QRectF page(layout.x + 5.0, y + (rowHeight - 11.0) / 2.0, 9.0, 11.0);
            painter->drawRoundedRect(page, 1.0, 1.0);
            painter->drawLine(QPointF(page.left() + 2.5, page.top() + 4.5),
                              QPointF(page.right() - 2.5, page.top() + 4.5));
            painter->drawLine(QPointF(page.left() + 2.5, page.top() + 7.0),
                              QPointF(page.right() - 2.5, page.top() + 7.0));
            painter->restore();
            const QFontMetricsF metrics(layout.font);
            const qreal baseline = y + (rowHeight - metrics.height()) / 2.0 + metrics.ascent();
            painter->setFont(layout.font);
            painter->setPen(m_foregroundColor);
            painter->drawText(QPointF(layout.x + 18.0, baseline), layout.embedTarget);
            if (!layout.embedExcerpt.isEmpty()) {
                painter->setPen(m_lineNumberColor);
                painter->drawText(QPointF(layout.x + 18.0 + layout.embedTargetWidth + 10.0, baseline),
                                  layout.embedExcerpt);
            }
            continue;
        }
        if (run.background.isValid()) {
            painter->fillRect(QRectF(layout.x - 1.0, y + 1.0, layout.width + 2.0, rowHeight - 2.0),
                              run.background);
        } else if (run.style & MdStyleCode) {
            painter->fillRect(QRectF(layout.x - 1.0, y + 2.0, layout.width + 2.0, rowHeight - 4.0),
                              QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                               m_foregroundColor.blueF(), 0.08));
        } else if (run.style & MdStyleMark) {
            const QColor accent = paletteRole(QStringLiteral("accent"), m_caretColor);
            painter->fillRect(QRectF(layout.x - 1.0, y + 2.0, layout.width + 2.0, rowHeight - 4.0),
                              QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.25));
        }
        const QString displayText = layout.text.isEmpty() ? run.text : layout.text;
        const int sourceStart = layout.sourceStart >= 0 ? layout.sourceStart : run.sourceStart;
        const int sourceEnd = layout.sourceEnd >= 0 ? layout.sourceEnd : run.sourceEnd;
        if (!matches.isEmpty() && sourceStart >= 0) {
            const QFontMetricsF metrics(layout.font);
            for (const LiteralSearchScanner::Match &match : matches) {
                const qint64 matchStart = match.start;
                const qint64 matchEnd = match.start + match.length;
                const qint64 overlapStart = qMax<qint64>(matchStart, sourceStart);
                const qint64 overlapEnd = qMin<qint64>(matchEnd, sourceEnd);
                if (overlapEnd <= overlapStart)
                    continue;
                const int localStart = qBound(0, static_cast<int>(overlapStart - sourceStart), displayText.size());
                const int localEnd = qBound(localStart, static_cast<int>(overlapEnd - sourceStart), displayText.size());
                if (localEnd <= localStart)
                    continue;
                const qreal left = layout.x + metrics.horizontalAdvance(displayText.left(localStart));
                const qreal right = layout.x + metrics.horizontalAdvance(displayText.left(localEnd));
                const bool current = m_search->hasCurrentMatch()
                                     && m_search->currentStart() == match.start
                                     && m_search->currentLength() == match.length;
                painter->fillRect(QRectF(left, y + 2.0, qMax<qreal>(2.0, right - left), rowHeight - 4.0),
                                  current ? m_currentMatchColor : m_matchColor);
            }
        }
        const QFontMetricsF metrics(layout.font);
        qreal baseline = y + (rowHeight - metrics.height()) / 2.0 + metrics.ascent();
        if (run.style & MdStyleSub)
            baseline += 3.0;
        else if (run.style & MdStyleSup)
            baseline -= 3.0;
        painter->setFont(layout.font);
        painter->setPen(color);
        painter->drawText(QPointF(layout.x, baseline), layout.text);
    }
}

void EditorItem::drawImageLayout(QPainter *painter, const MarkdownRunLayout &layout,
                                 qreal x, qreal y, qreal rowHeight, int lineIndex) const
{
    Q_UNUSED(rowHeight);
    const QRectF rect(x, y + 2.0, layout.imageWidth, layout.imageHeight);
    const QColor accent = paletteRole(QStringLiteral("accent"), m_caretColor);
    if (!layout.imageErrorKey.isEmpty()) {
        painter->save();
        painter->setPen(QPen(QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                             m_foregroundColor.blueF(), 0.18), 1.0));
        painter->setBrush(QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.05));
        painter->drawRoundedRect(rect, 3.0, 3.0);
        QFont font = m_font;
        font.setPixelSize(qMax(9, m_fontPixelSize - 1));
        painter->setFont(font);
        painter->setPen(m_foregroundColor);
        const QString message = m_imageLabels.value(layout.imageErrorKey,
                                                    layout.imageErrorKey).toString();
        const QFontMetricsF metrics(font);
        const qreal textHeight = layout.imageCanFind || layout.imageCanFix ? 24.0 : rect.height() - 12.0;
        painter->drawText(QRectF(rect.left() + 8.0, rect.top() + 4.0, rect.width() - 16.0,
                                 textHeight),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          metrics.elidedText(message, Qt::ElideRight, rect.width() - 16.0));
        if (layout.imageCanFind || layout.imageCanFix) {
            const qreal buttonWidth = qMin<qreal>(96.0, (rect.width() - 22.0) / 2.0);
            const qreal buttonY = rect.bottom() - 28.0;
            const QRectF findRect(rect.left() + 8.0, buttonY, buttonWidth, 22.0);
            const QRectF fixRect(findRect.right() + 6.0, buttonY,
                                 qMax<qreal>(40.0, rect.width() - buttonWidth - 22.0), 22.0);
            auto drawButton = [&](const QRectF &r, const QString &label) {
                painter->setPen(QPen(QColor::fromRgbF(accent.redF(), accent.greenF(),
                                                     accent.blueF(), 0.55), 1.0));
                painter->setBrush(QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(),
                                                   0.12));
                painter->drawRoundedRect(r, 2.0, 2.0);
                painter->setPen(accent);
                painter->drawText(r, Qt::AlignCenter,
                                  metrics.elidedText(label, Qt::ElideRight, r.width() - 4.0));
            };
            if (layout.imageCanFind)
                drawButton(findRect, m_imageLabels.value(QStringLiteral("image.action.find"),
                                                        QStringLiteral("Find file")).toString());
            if (layout.imageCanFix)
                drawButton(fixRect, m_imageLabels.value(QStringLiteral("image.action.fix"),
                                                       QStringLiteral("Fix link")).toString());
        }
        painter->restore();
        return;
    }
    if (layout.imageLoading || layout.imageData.isNull()) {
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.07));
        painter->drawRoundedRect(rect, 3.0, 3.0);
        painter->setPen(m_lineNumberColor);
        painter->drawText(rect, Qt::AlignCenter, QStringLiteral("\u2026"));
        painter->restore();
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->drawImage(rect, layout.imageData);
    const bool resizeActive = m_resize.active && m_resize.line == lineIndex
                              && m_resize.sourceStart == layout.sourceStart;
    const bool hovered = m_hoverImageLine == lineIndex
                         && m_hoverImageSourceStart == layout.sourceStart;
    if (resizeActive || hovered) {
        const QRectF handle(rect.right() - 11.0, rect.bottom() - 11.0, 10.0, 10.0);
        painter->setPen(QPen(accent, 1.2));
        painter->setBrush(QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.55));
        painter->drawRect(handle);
    }
    painter->restore();
}

void EditorItem::drawCheckbox(QPainter *painter, qreal x, qreal y, qreal rowHeight, bool checked) const
{
    const qreal size = 12.0;
    const qreal top = y + (rowHeight - size) / 2.0;
    const QColor color = checked ? paletteRole(QStringLiteral("accent"), m_caretColor) : m_lineNumberColor;
    painter->setPen(QPen(color, 1.4));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(x + 1.0, top, size, size), 2.0, 2.0);
    if (checked) {
        painter->setPen(QPen(color, 1.8));
        QPolygonF check;
        check << QPointF(x + 4.0, top + 6.0) << QPointF(x + 6.5, top + 8.5)
              << QPointF(x + 10.0, top + 4.0);
        painter->drawPolyline(check);
    }
}

void EditorItem::drawMarkdownTable(QPainter *painter, int lineIndex, const MarkdownLine &line,
                                   const MarkdownBlock &block, qreal y) const
{
    if (line.tableSeparator)
        return;
    const qreal startX = textLeft() - m_xOffset;
    const qreal rowHeight = qMax(m_lineHeight, lineHeightAt(lineIndex));
    QVector<qreal> widths = markdownTableColumnWidths(block);
    const int cols = qMax(widths.size(), line.tableCells.size());
    if (cols <= 0)
        return;
    while (widths.size() < cols)
        widths.append(qMax<qreal>(56.0, m_fontPixelSize * 4.5));
    qreal totalWidth = 0.0;
    for (qreal width : widths)
        totalWidth += width;

    const int rowOrdinal = qMax(0, lineIndex - block.startLine - 1);

    QVector<QVector<MarkdownRun>> preparedRuns(cols);
    QVector<QVector<MarkdownRowLayout>> cellRows(cols);
    int maxRows = 1;
    qreal colX = startX;
    for (int c = 0; c < cols; ++c) {
        const qreal colWidth = widths.at(c);
        QVector<MarkdownRun> cellRuns = line.tableCells.value(c);
        if (line.tableHeader) {
            for (MarkdownRun &run : cellRuns) {
                if (run.color == MdColorDefault && !run.customColor.isValid()
                    && run.tokenKind == 0)
                    run.style |= MdStyleBold;
            }
        }
        preparedRuns[c] = cellRuns;
        if (!cellRuns.isEmpty()) {
            MarkdownLine cellLine;
            cellLine.runs = cellRuns;
            cellLine.align = block.tableAligns.value(c, 0);
            const qreal inner = qMax<qreal>(20.0, colWidth - 2.0 * TableCellPadding);
            cellRows[c] = layoutMarkdownRows(cellLine, lineIndex, colX + TableCellPadding, inner,
                                             line.tableHeader, true);
            maxRows = qMax(maxRows, cellRows.at(c).size());
        }
        colX += colWidth;
    }
    const qreal topPad = qMax<qreal>(0.0, (rowHeight - maxRows * m_lineHeight) / 2.0);

    const auto fillAlpha = [&](const QRectF &rect, qreal alpha) {
        painter->fillRect(rect, QColor::fromRgbF(m_foregroundColor.redF(),
                                                 m_foregroundColor.greenF(),
                                                 m_foregroundColor.blueF(), alpha));
    };

    if (line.tableHeader)
        fillAlpha(QRectF(startX, y, totalWidth, rowHeight), 0.085);
    else if (rowOrdinal % 2 == 0)
        fillAlpha(QRectF(startX, y, totalWidth, rowHeight), 0.025);

    const qint64 selStart = selectionStart();
    const qint64 selEnd = selectionEnd();
    if (m_document && selEnd > selStart) {
        const qint64 rowStart = m_document->lineStart(lineIndex);
        const qint64 rowEnd = rowStart + m_document->lineText(lineIndex).size();
        if (selStart <= rowEnd && selEnd >= rowStart) {
            QColor color = m_selectionColor;
            if (color.alpha() == 255)
                color.setAlphaF(0.35);
            painter->fillRect(QRectF(startX, y, totalWidth, rowHeight), color);
        }
    }

    if (m_tableSelectionActive && m_tableSelectionStartLine == block.startLine
        && m_tableSelectionEndLine == block.endLine) {
        const int minRow = qMin(m_tableSelectionAnchorRow, m_tableSelectionFocusRow);
        const int maxRow = qMax(m_tableSelectionAnchorRow, m_tableSelectionFocusRow);
        const int minCol = qMin(m_tableSelectionAnchorCol, m_tableSelectionFocusCol);
        const int maxCol = qMax(m_tableSelectionAnchorCol, m_tableSelectionFocusCol);
        const int logicalRow = line.tableHeader ? 0 : (lineIndex - block.startLine - 1);
        if (logicalRow >= minRow && logicalRow <= maxRow) {
            QColor color = m_selectionColor;
            if (color.alpha() == 255)
                color.setAlphaF(0.35);
            qreal cellX = startX;
            for (int c = 0; c < cols; ++c) {
                if (c >= minCol && c <= maxCol)
                    painter->fillRect(QRectF(cellX, y, widths.at(c), rowHeight), color);
                cellX += widths.at(c);
            }
        }
    }

    fillAlpha(QRectF(startX, y, totalWidth, 1.0), line.tableHeader ? 0.2 : 0.085);
    fillAlpha(QRectF(startX, y + rowHeight - 1.0, totalWidth, 1.0),
              line.tableHeader ? 0.22 : 0.085);

    colX = startX;
    for (int c = 0; c < cols; ++c) {
        const qreal colWidth = widths.at(c);
        const qreal borderAlpha = line.tableHeader ? 0.16 : 0.09;
        fillAlpha(QRectF(colX, y, 1.0, rowHeight), borderAlpha);
        if (c == cols - 1)
            fillAlpha(QRectF(colX + colWidth - 1.0, y, 1.0, rowHeight), borderAlpha);

        const QVector<MarkdownRun> &cellRuns = preparedRuns.at(c);
        const QVector<MarkdownRowLayout> &rows = cellRows.at(c);
        if (!cellRuns.isEmpty() && !rows.isEmpty()) {
            MarkdownLine cellLine;
            cellLine.runs = cellRuns;
            painter->save();
            painter->setClipRect(QRectF(colX + 1.0, y, qMax<qreal>(0.0, colWidth - 2.0), rowHeight));
            for (int r = 0; r < rows.size(); ++r) {
                paintMarkdownRuns(painter, lineIndex, cellLine, cellRuns, rows.at(r).layouts,
                                  y + topPad + r * m_lineHeight, m_lineHeight, line.tableHeader);
            }
            painter->restore();
        }
        colX += colWidth;
    }
}

void EditorItem::drawMarkdownLine(QPainter *painter, int lineIndex, qreal y,
                                  const QSet<int> &activeBlocks) const
{
    Q_UNUSED(activeBlocks);
    if (!m_markdownPreview)
        return;
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (line.blockIndex < 0)
        return;
    const MarkdownBlock &block = m_markdownPreview->block(line.blockIndex);
    const qreal rowHeight = markdownBaseRowHeight(lineIndex, line, block);
    if (rowHeight <= 0.0)
        return;
    if (line.horizontalRule || block.kind == MarkdownBlockKind::ThematicBreak) {
        painter->fillRect(QRectF(textLeft() - m_xOffset, y + rowHeight / 2.0,
                                 qMax<qreal>(0.0, width() - textLeft() - rightPadding() + m_xOffset), 1.0),
                          QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.2));
        return;
    }
    if (block.kind == MarkdownBlockKind::Table) {
        drawMarkdownTable(painter, lineIndex, line, block, y);
        return;
    }
    if (block.kind == MarkdownBlockKind::Frontmatter) {
        drawFrontmatterLine(painter, lineIndex, block, y);
        return;
    }
    if (block.kind == MarkdownBlockKind::CodeBlock && block.codeFenced
        && lineIndex == block.startLine) {
        if (!line.runs.isEmpty()) {
            const QString label = line.runs.first().text;
            QFont labelFont = m_font;
            labelFont.setPixelSize(qMax(8, m_fontPixelSize - 1));
            const QFontMetricsF labelMetrics(labelFont);
            painter->setFont(labelFont);
            painter->setPen(m_lineNumberColor);
            const qreal baseline = y + (rowHeight - labelMetrics.height()) / 2.0
                                   + labelMetrics.ascent();
            painter->drawText(QPointF(width() - rightPadding() - labelMetrics.horizontalAdvance(label),
                                      baseline),
                              label);
        }
        return;
    }
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task) {
        drawCheckbox(painter, startX, y, rowHeight, line.taskChecked);
        startX += 3.0 * charW;
    }
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
    if (markdownBlockWraps(block)) {
        const int cacheKey = lineIndex * 2 + 1;
        CachedPaintRows cached;
        const auto cacheIt = m_paintRowCache.constFind(cacheKey);
        if (cacheIt != m_paintRowCache.constEnd()
            && cacheIt->requestImages
            && qFuzzyCompare(cacheIt->viewWidth + 1.0, width() + 1.0)
            && qFuzzyCompare(cacheIt->startX + 1.0, startX + 1.0)) {
            cached = cacheIt.value();
        } else {
            cached.viewWidth = width();
            cached.startX = startX;
            cached.requestImages = true;
            cached.rows = layoutMarkdownRows(line, lineIndex, startX, available, false, true);
            cached.heights = markdownRowHeights(lineIndex, cached.rows);
            if (m_paintRowCache.size() > 4096)
                m_paintRowCache.clear();
            m_paintRowCache.insert(cacheKey, cached);
        }
        qreal rowTop = y;
        for (int r = 0; r < cached.rows.size(); ++r) {
            const qreal rowHeightForRow = cached.heights.value(r, rowHeight);
            paintMarkdownRuns(painter, lineIndex, line, line.runs, cached.rows.at(r).layouts,
                              rowTop, rowHeightForRow, false);
            rowTop += rowHeightForRow;
        }
    } else {
        const auto layouts = layoutMarkdownRuns(line, lineIndex, startX, false, true);
        paintMarkdownRuns(painter, lineIndex, line, line.runs, layouts, y, rowHeight, false);
    }
}

void EditorItem::drawFrontmatterLine(QPainter *painter, int lineIndex,
                                     const MarkdownBlock &block, qreal y) const
{
    if (!m_document)
        return;
    const qreal rowHeight = lineHeightAt(lineIndex);
    if (rowHeight <= 0.0)
        return;
    const qreal charW = markdownCharWidth();
    const qreal startX = textLeft() - m_xOffset + charW;
    const QFontMetricsF metrics(m_font);
    const qreal baseline = y + (rowHeight - metrics.height()) / 2.0 + metrics.ascent();
    if (lineIndex == block.startLine) {
        if (!m_frontmatterLabel.isEmpty()) {
            QFont labelFont = m_font;
            labelFont.setWeight(QFont::DemiBold);
            const QFontMetricsF labelMetrics(labelFont);
            painter->setFont(labelFont);
            painter->setPen(m_lineNumberColor);
            painter->drawText(QPointF(startX,
                                      y + (rowHeight - labelMetrics.height()) / 2.0
                                          + labelMetrics.ascent()),
                              m_frontmatterLabel);
        }
        return;
    }
    const MarkdownProperty *property = nullptr;
    for (const MarkdownProperty &candidate : block.frontmatterProperties) {
        if (candidate.keyLine == lineIndex) {
            property = &candidate;
            break;
        }
        if (candidate.itemLines.contains(lineIndex))
            return;
    }
    if (!property) {
        const QString trimmed = m_document->lineText(lineIndex).trimmed();
        if (!trimmed.isEmpty()) {
            painter->setFont(m_font);
            painter->setPen(m_lineNumberColor);
            painter->drawText(QPointF(startX, baseline), trimmed);
        }
        return;
    }

    const qreal keyX = startX + 18.0;
    const qreal valueX = startX + qMax<qreal>(150.0, 18.0 * charW);
    const qreal iconMid = y + rowHeight / 2.0;
    const QColor accent = paletteRole(QStringLiteral("accent"), m_caretColor);
    painter->save();
    painter->setPen(QPen(m_lineNumberColor, 1.2));
    painter->setBrush(Qt::NoBrush);
    if (property->isList) {
        QPolygonF tag;
        tag << QPointF(startX + 4.0, iconMid - 4.0) << QPointF(startX + 9.0, iconMid - 4.0)
            << QPointF(startX + 14.0, iconMid + 1.0) << QPointF(startX + 9.0, iconMid + 5.0)
            << QPointF(startX + 4.0, iconMid + 1.0);
        painter->drawPolygon(tag);
        painter->drawLine(QPointF(startX + 8.0, iconMid - 1.5),
                          QPointF(startX + 8.5, iconMid - 1.0));
    } else {
        painter->drawLine(QPointF(startX + 3.0, iconMid - 3.5),
                          QPointF(startX + 13.0, iconMid - 3.5));
        painter->drawLine(QPointF(startX + 3.0, iconMid),
                          QPointF(startX + 13.0, iconMid));
        painter->drawLine(QPointF(startX + 3.0, iconMid + 3.5),
                          QPointF(startX + 9.0, iconMid + 3.5));
    }
    painter->restore();

    painter->setFont(m_font);
    painter->setPen(m_lineNumberColor);
    painter->drawText(QPointF(keyX, baseline), property->key);

    auto drawChip = [&](const QString &text, qreal x) {
        if (text.isEmpty())
            return x;
        QFont chipFont = m_font;
        chipFont.setPixelSize(qMax(8, m_fontPixelSize - 1));
        const QFontMetricsF chipMetrics(chipFont);
        const qreal chipWidth = chipMetrics.horizontalAdvance(text) + 18.0;
        const qreal chipHeight = qMin<qreal>(22.0, rowHeight - 4.0);
        const QRectF chipRect(x, y + (rowHeight - chipHeight) / 2.0, chipWidth, chipHeight);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.13));
        painter->drawRoundedRect(chipRect, chipHeight / 2.0, chipHeight / 2.0);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.32),
                             1.0));
        painter->drawRoundedRect(chipRect, chipHeight / 2.0, chipHeight / 2.0);
        painter->setFont(chipFont);
        painter->setPen(accent);
        painter->drawText(QPointF(x + 9.0,
                                  y + (rowHeight - chipMetrics.height()) / 2.0
                                      + chipMetrics.ascent()),
                          text);
        return x + chipWidth + 6.0;
    };

    if (property->isList) {
        qreal x = valueX;
        for (const QString &item : property->listValues)
            x = drawChip(item, x);
        return;
    }
    if (!property->value.isEmpty()) {
        painter->setPen(m_foregroundColor);
        painter->drawText(QPointF(valueX, baseline), property->value);
    }
}

qint64 EditorItem::renderedPositionAt(int lineIndex, const QPointF &point) const
{
    if (!m_document || !m_markdownPreview)
        return 0;
    const qint64 lineStart = m_document->lineStart(lineIndex);
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (line.blockIndex < 0)
        return lineStart;
    const MarkdownBlock &block = m_markdownPreview->block(line.blockIndex);
    const QString rawLine = m_document->lineText(lineIndex);
    const qreal charW = qMax<qreal>(1.0, markdownCharWidth());
    if (line.horizontalRule || line.tableSeparator) {
        const int col = qBound(0, static_cast<int>(std::lround((point.x() - (textLeft() - m_xOffset)) / charW)),
                               rawLine.size());
        return lineStart + col;
    }
    if (block.kind == MarkdownBlockKind::Frontmatter) {
        const qreal startX = textLeft() - m_xOffset + charW;
        const int col = qBound(0, static_cast<int>(std::lround((point.x() - startX) / charW)),
                               rawLine.size());
        return lineStart + col;
    }
    if (block.kind == MarkdownBlockKind::Table) {
        int tableCol = 0;
        const QVector<qreal> widths = markdownTableColumnWidths(block);
        if (!widths.isEmpty()) {
            qreal colX = textLeft() - m_xOffset;
            while (tableCol + 1 < widths.size() && point.x() > colX + widths.at(tableCol)) {
                colX += widths.at(tableCol);
                ++tableCol;
            }
            tableCol = qBound(0, tableCol, widths.size() - 1);
            const QVector<MarkdownRun> cellRuns = line.tableCells.value(tableCol);
            if (!cellRuns.isEmpty()) {
                MarkdownLine cellLine;
                cellLine.runs = cellRuns;
                cellLine.align = block.tableAligns.value(tableCol, 0);
                const qreal inner = qMax<qreal>(20.0, widths.value(tableCol) - 2.0 * TableCellPadding);
                const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
                        cellLine, lineIndex, colX + TableCellPadding, inner, line.tableHeader, true);
                if (!rows.isEmpty()) {
                    const qreal cellTop = lineY(lineIndex) + 5.0;
                    const int rowIndex = qBound(0,
                            static_cast<int>(std::floor((point.y() - cellTop) / m_lineHeight)),
                            rows.size() - 1);
                    for (const MarkdownRunLayout &layout : rows.at(rowIndex).layouts) {
                        if (layout.runIndex < 0 || layout.runIndex >= cellRuns.size())
                            continue;
                        const MarkdownRun &run = cellRuns.at(layout.runIndex);
                        if (point.x() < layout.x || point.x() > layout.x + layout.width)
                            continue;
                        const QFontMetricsF metrics(layout.font);
                        int best = 0;
                        qreal bestDistance = 1e9;
                        const QString &text = layout.text.isEmpty() ? run.text : layout.text;
                        if (!layout.embed) {
                            for (int k = 0; k <= text.size(); ++k) {
                                const qreal w = k == 0 ? 0.0 : metrics.horizontalAdvance(text.left(k));
                                const qreal distance = std::abs(point.x() - (layout.x + w));
                                if (distance < bestDistance) {
                                    bestDistance = distance;
                                    best = k;
                                }
                            }
                        }
                        const int baseSource = layout.sourceStart >= 0 ? layout.sourceStart : run.sourceStart;
                        const int sourceColumn = baseSource >= 0 ? baseSource + best : 0;
                        return lineStart + qBound(0, sourceColumn, rawLine.size());
                    }
                }
            }
        }
        const int caret = markdownTableCellCaretOffset(rawLine, tableCol);
        return lineStart + qBound(0, caret, rawLine.size());
    }
    if (line.runs.isEmpty())
        return lineStart;
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    const auto resolveLayout = [&](const MarkdownRunLayout &layout,
                                   const QVector<MarkdownRun> &runList) -> qint64 {
        if (layout.runIndex < 0 || layout.runIndex >= runList.size())
            return lineStart;
        const MarkdownRun &run = runList.at(layout.runIndex);
        if (layout.image) {
            const int col = run.sourceStart >= 0 ? run.sourceStart : 0;
            return lineStart + qBound(0, col, rawLine.size());
        }
        const QFontMetricsF metrics(layout.font);
        int best = 0;
        qreal bestDistance = 1e9;
        const QString &text = layout.text.isEmpty() ? run.text : layout.text;
        if (!layout.embed) {
            const qreal localX = qBound<qreal>(0.0, point.x() - layout.x, layout.width);
            for (int k = 0; k <= text.size(); ++k) {
                const qreal w = k == 0 ? 0.0 : metrics.horizontalAdvance(text.left(k));
                const qreal distance = std::abs(localX - w);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = k;
                }
            }
        }
        const int baseSource = layout.sourceStart >= 0 ? layout.sourceStart : run.sourceStart;
        const int sourceColumn = baseSource >= 0 ? baseSource + best : 0;
        return lineStart + qBound(0, sourceColumn, rawLine.size());
    };
    const auto resolveNearestLayout = [&](const QVector<MarkdownRunLayout> &layouts) -> qint64 {
        const MarkdownRunLayout *closest = nullptr;
        qreal closestDistance = 1e9;
        for (const MarkdownRunLayout &layout : layouts) {
            const qreal left = layout.x;
            const qreal right = layout.x + layout.width;
            const qreal distance = point.x() < left ? left - point.x()
                                  : point.x() > right ? point.x() - right : 0.0;
            if (distance < closestDistance) {
                closestDistance = distance;
                closest = &layout;
            }
        }
        return closest ? resolveLayout(*closest, line.runs) : -1;
    };
    if (markdownBlockWraps(block)) {
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, lineIndex, startX, available,
                                                                   false, true);
        if (!rows.isEmpty()) {
            const int rowIndex = markdownRowIndexAt(lineIndex, rows,
                                                    point.y() - lineY(lineIndex));
            const qint64 resolved = resolveNearestLayout(rows.at(rowIndex).layouts);
            if (resolved >= 0)
                return resolved;
            for (int r = rowIndex; r >= 0; --r) {
                if (!rows.at(r).layouts.isEmpty()) {
                    const MarkdownRunLayout &layout = rows.at(r).layouts.last();
                    if (layout.sourceEnd >= 0)
                        return lineStart + qBound(0, layout.sourceEnd, rawLine.size());
                }
            }
        }
        return lineStart;
    }
    const auto layouts = layoutMarkdownRuns(line, lineIndex, startX, false, true);
    const qint64 resolved = resolveNearestLayout(layouts);
    if (resolved >= 0)
        return resolved;
    const MarkdownRun &lastRun = line.runs.last();
    int sourceColumn = lastRun.sourceEnd >= 0 ? lastRun.sourceEnd : rawLine.size();
    return lineStart + qBound(0, sourceColumn, rawLine.size());
}

bool EditorItem::imageHitAt(const QPointF &point, ContextImage *context, bool *onHandle,
                            QString *action) const
{
    if (onHandle)
        *onHandle = false;
    if (action)
        action->clear();
    if (!m_document || !m_markdownPreview || !previewActive() || !markdownUsable())
        return false;
    const qreal contentY = point.y() - topPadding() + m_scrollY;
    const int lineIndex = lineAtContentY(contentY);
    const QSet<int> active = activeMarkdownBlocks();
    if (!lineRenderedNow(lineIndex, active))
        return false;
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (line.blockIndex < 0)
        return false;
    const MarkdownBlock &block = m_markdownPreview->block(line.blockIndex);
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
    QVector<MarkdownRunLayout> layouts;
    qreal rowTop = lineY(lineIndex);
    if (markdownBlockWraps(block)) {
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, lineIndex, startX, available,
                                                                   false, true);
        if (rows.isEmpty())
            return false;
        qreal rowOffset = 0.0;
        qreal rowHeightForRow = 0.0;
        const int rowIndex = markdownRowIndexAt(lineIndex, rows, point.y() - rowTop,
                                                &rowOffset, &rowHeightForRow);
        Q_UNUSED(rowHeightForRow);
        rowTop += rowOffset;
        layouts = rows.at(rowIndex).layouts;
    } else {
        layouts = layoutMarkdownRuns(line, lineIndex, startX, false, true);
    }
    for (const MarkdownRunLayout &layout : layouts) {
        if (!layout.image || layout.runIndex < 0 || layout.runIndex >= line.runs.size())
            continue;
        const QRectF rect(layout.x, rowTop + 2.0, layout.imageWidth, layout.imageHeight);
        if (!rect.contains(point))
            continue;
        const MarkdownRun &run = line.runs.at(layout.runIndex);
        if (run.sourceStart < 0 || run.sourceEnd < run.sourceStart)
            continue;
        if (context) {
            ContextImage ctx;
            ctx.valid = true;
            ctx.line = lineIndex;
            ctx.sourceStart = run.sourceStart;
            ctx.sourceLength = run.sourceEnd - run.sourceStart;
            ctx.kind = run.imageKind;
            ctx.target = run.imageTarget;
            ctx.alt = run.text;
            ctx.wiki = run.imageKind == MarkdownImageKind::Wiki;
            ctx.error = !layout.imageErrorKey.isEmpty();
            ctx.canResize = !ctx.error;
            ctx.canFix = layout.imageCanFix;
            ctx.width = qRound(layout.imageWidth);
            ctx.height = qRound(layout.imageHeight);
            const qint64 lineStart = m_document->lineStart(lineIndex);
            ctx.linkText = m_document->slice(lineStart + ctx.sourceStart, ctx.sourceLength);
            if (ctx.error) {
                const qreal buttonWidth = qMin<qreal>(96.0, (rect.width() - 22.0) / 2.0);
                const qreal buttonY = rect.bottom() - 28.0;
                const QRectF findRect(rect.left() + 8.0, buttonY, buttonWidth, 22.0);
                const QRectF fixRect(findRect.right() + 6.0, buttonY,
                                     qMax<qreal>(40.0, rect.width() - buttonWidth - 22.0), 22.0);
                if (action && layout.imageCanFind && findRect.contains(point))
                    *action = QStringLiteral("find");
                else if (action && layout.imageCanFix && fixRect.contains(point))
                    *action = QStringLiteral("fix");
            } else if (onHandle) {
                const QRectF handle(rect.right() - 16.0, rect.bottom() - 16.0, 16.0, 16.0);
                if (handle.contains(point))
                    *onHandle = true;
            }
            *context = ctx;
        }
        return true;
    }
    return false;
}

QString EditorItem::resizedImageLink(const QString &link, MarkdownImageKind kind,
                                     int width, int height) const
{
    if (kind == MarkdownImageKind::Wiki) {
        if (!link.startsWith(QStringLiteral("![[")) || !link.endsWith(QStringLiteral("]]")))
            return link;
        const QString inner = link.mid(3, link.size() - 5);
        const int pipe = inner.indexOf(QLatin1Char('|'));
        const QString target = (pipe >= 0 ? inner.left(pipe) : inner).trimmed();
        if (target.isEmpty())
            return link;
        if (width <= 0 || !ImageUtils::validateDisplaySize(width, height))
            return QStringLiteral("![[") + target + QStringLiteral("]]");
        const QString size = height > 0 ? QStringLiteral("%1x%2").arg(width).arg(height)
                                        : QString::number(width);
        return QStringLiteral("![[") + target + QLatin1Char('|') + size + QStringLiteral("]]");
    }
    const int open = link.indexOf(QStringLiteral("]("));
    if (open < 0 || !link.endsWith(QLatin1Char(')')))
        return link;
    const int close = link.size() - 1;
    const QString inner = link.mid(open + 2, close - open - 2).trimmed();
    int destEnd = 0;
    if (inner.startsWith(QLatin1Char('<'))) {
        const int gt = inner.indexOf(QLatin1Char('>'));
        destEnd = gt >= 0 ? gt + 1 : inner.size();
    } else {
        int space = 0;
        while (space < inner.size() && !inner.at(space).isSpace())
            ++space;
        destEnd = space;
    }
    const QString dest = inner.left(destEnd);
    if (dest.isEmpty())
        return link;
    QString result = link.left(open + 2) + dest;
    if (width > 0 && ImageUtils::validateDisplaySize(width, height))
        result += QStringLiteral(" \"") + ImageUtils::formatTitleDisplaySize(width, height)
                  + QLatin1Char('"');
    result += QLatin1Char(')');
    return result;
}

QString EditorItem::rebuiltImageLink(const ContextImage &context, const QString &newTarget) const
{
    const QString target = newTarget.trimmed();
    if (context.linkText.isEmpty() || target.isEmpty() || target.contains(QChar(0)))
        return {};
    if (context.kind == MarkdownImageKind::Wiki) {
        const QString link = context.linkText;
        if (!link.startsWith(QStringLiteral("![[")) || !link.endsWith(QStringLiteral("]]")))
            return {};
        const QString inner = link.mid(3, link.size() - 5);
        const int pipe = inner.indexOf(QLatin1Char('|'));
        const QString suffix = pipe >= 0 ? inner.mid(pipe) : QString();
        return QStringLiteral("![[") + target + suffix + QStringLiteral("]]");
    }
    if (context.kind == MarkdownImageKind::Markdown) {
        const QString link = context.linkText;
        const int open = link.indexOf(QStringLiteral("]("));
        if (open < 0 || !link.endsWith(QLatin1Char(')')))
            return {};
        const int close = link.size() - 1;
        const QString inner = link.mid(open + 2, close - open - 2).trimmed();
        int destEnd = 0;
        if (inner.startsWith(QLatin1Char('<'))) {
            const int gt = inner.indexOf(QLatin1Char('>'));
            destEnd = gt >= 0 ? gt + 1 : inner.size();
        } else {
            while (destEnd < inner.size() && !inner.at(destEnd).isSpace())
                ++destEnd;
        }
        const QString rest = inner.mid(destEnd);
        return link.left(open + 2) + target + rest + QLatin1Char(')');
    }
    return {};
}

void EditorItem::replaceDocumentRange(int line, int column, int length, const QString &text)
{
    if (!m_document || line < 0 || line >= m_document->lineCount() || column < 0 || length < 0)
        return;
    const qint64 start = m_document->lineStart(line) + column;
    if (start < 0 || start + length > m_document->length())
        return;
    m_suppressAutoEnsure = true;
    m_document->edit(start, length, text);
    m_suppressAutoEnsure = false;
    invalidateLineLayout();
    m_cursor = qBound<qint64>(0, m_cursor, m_document->length());
    m_anchor = qBound<qint64>(0, m_anchor, m_document->length());
    update();
}

bool EditorItem::tableEditingAvailable() const
{
    return m_document && m_languageId == LanguageId::Markdown
           && !m_document->isLargeFileMode();
}

QStringList EditorItem::documentLines() const
{
    QStringList lines;
    if (!m_document)
        return lines;
    lines.reserve(m_document->lineCount());
    for (int i = 0; i < m_document->lineCount(); ++i)
        lines.append(m_document->lineText(i));
    return lines;
}

bool EditorItem::findTableAtLineFast(int line, MarkdownTable *table, int *logicalRow,
                                     bool *isSeparator) const
{
    if (!m_document || line < 0 || line >= m_document->lineCount())
        return false;

    if (previewActive() && m_markdownPreview && m_markdownPreview->hasData()
        && m_markdownPreview->lineCount() == m_document->lineCount()) {
        const int bi = m_markdownPreview->blockForLine(line);
        if (bi < 0)
            return false;
        const MarkdownBlock &block = m_markdownPreview->block(bi);
        if (block.kind != MarkdownBlockKind::Table)
            return false;
        QStringList local;
        local.reserve(block.endLine - block.startLine + 1);
        for (int l = block.startLine; l <= block.endLine; ++l)
            local.append(m_document->lineText(l));
        const QVector<MarkdownTable> parsed = findMarkdownTables(local);
        if (parsed.isEmpty())
            return false;
        MarkdownTable found = parsed.first();
        found.startLine += block.startLine;
        found.endLine += block.startLine;
        if (table)
            *table = found;
        if (isSeparator)
            *isSeparator = line == found.startLine + 1;
        if (logicalRow) {
            if (line <= found.startLine + 1)
                *logicalRow = 0;
            else
                *logicalRow = line - found.startLine - 1;
        }
        return true;
    }

    const QString raw = m_document->lineText(line);
    bool hasPipe = false;
    for (int i = 0; i < raw.size(); ++i) {
        if (raw.at(i) != QLatin1Char('|'))
            continue;
        int backslashes = 0;
        for (int k = i - 1; k >= 0 && raw.at(k) == QLatin1Char('\\'); --k)
            ++backslashes;
        if (backslashes % 2 == 0) {
            hasPipe = true;
            break;
        }
    }
    if (!hasPipe)
        return false;
    return findMarkdownTableAtLine(documentLines(), line, table, logicalRow, isSeparator);
}

bool EditorItem::fillTableContext(int line, int column, QVariantMap *out) const
{
    if (!out || !tableEditingAvailable())
        return false;
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    if (!findTableAtLineFast(line, &table, &logicalRow, &isSeparator))
        return false;
    const int cols = table.columns();
    const int clampedColumn = qBound(0, column, qMax(0, cols - 1));
    const bool isHeader = line == table.startLine;
    (*out)[QStringLiteral("available")] = true;
    (*out)[QStringLiteral("inTable")] = true;
    (*out)[QStringLiteral("line")] = line;
    (*out)[QStringLiteral("column")] = clampedColumn;
    (*out)[QStringLiteral("isHeader")] = isHeader;
    (*out)[QStringLiteral("isSeparator")] = isSeparator;
    (*out)[QStringLiteral("canInsertRowAbove")] = !isHeader && !isSeparator;
    (*out)[QStringLiteral("canDeleteRow")] = !isHeader && !isSeparator && !table.rows.isEmpty();
    (*out)[QStringLiteral("canDeleteColumn")] = cols > 1;
    return true;
}

QVariantMap EditorItem::tableContextAt(qreal x, qreal y)
{
    QVariantMap result;
    result.insert(QStringLiteral("available"), tableEditingAvailable());
    result.insert(QStringLiteral("inTable"), false);
    result.insert(QStringLiteral("line"), -1);
    result.insert(QStringLiteral("column"), -1);
    result.insert(QStringLiteral("isHeader"), false);
    result.insert(QStringLiteral("isSeparator"), false);
    result.insert(QStringLiteral("canInsertRowAbove"), false);
    result.insert(QStringLiteral("canDeleteRow"), false);
    result.insert(QStringLiteral("canDeleteColumn"), false);
    if (!tableEditingAvailable())
        return result;

    const QPointF point(x, y);
    int line = -1;
    int column = -1;
    bool hasTarget = false;
    if (previewActive() && m_markdownPreview) {
        m_markdownPreview->ensureParsed();
        if (markdownUsable()) {
            const qreal contentY = point.y() - topPadding() + m_scrollY;
            const int lineIndex = lineAtContentY(contentY);
            if (lineRenderedNow(lineIndex, activeMarkdownBlocks())) {
                const MarkdownLine &ml = m_markdownPreview->line(lineIndex);
                if (ml.blockIndex >= 0) {
                    const MarkdownBlock &block = m_markdownPreview->block(ml.blockIndex);
                    if (block.kind == MarkdownBlockKind::Table) {
                        const QVector<qreal> widths = markdownTableColumnWidths(block);
                        int col = 0;
                        qreal colX = textLeft() - m_xOffset;
                        while (col + 1 < widths.size() && point.x() > colX + widths.at(col)) {
                            colX += widths.at(col);
                            ++col;
                        }
                        line = lineIndex;
                        column = qMax(0, col);
                        hasTarget = true;
                    }
                }
            }
        }
    }
    if (!hasTarget) {
        const qint64 offset = positionAt(point);
        line = m_document->lineForOffset(offset);
        const qint64 lineStart = m_document->lineStart(line);
        const int sourceColumn = static_cast<int>(qBound<qint64>(0, offset - lineStart,
                                                                 m_document->lineText(line).size()));
        const int parsedColumn = markdownTableCellColumnAt(m_document->lineText(line), sourceColumn);
        if (!fillTableContext(line, parsedColumn, &result))
            return result;
        return result;
    }
    if (!fillTableContext(line, column, &result))
        return result;
    return result;
}

bool EditorItem::resolveTableCommand(int line, int column, MarkdownTable *table, int *logicalRow,
                                     bool *isSeparator, int *clampedColumn) const
{
    if (!tableEditingAvailable())
        return false;
    int row = 0;
    bool separator = false;
    if (!findTableAtLineFast(line, table, &row, &separator))
        return false;
    const int cols = table->columns();
    if (cols <= 0)
        return false;
    if (logicalRow)
        *logicalRow = row;
    if (isSeparator)
        *isSeparator = separator;
    if (clampedColumn)
        *clampedColumn = qBound(0, column, cols - 1);
    return true;
}

bool EditorItem::applyTableLinesEdit(int startLine, int endLine, const QStringList &newLines,
                                     int targetLineOffset, int targetColumn)
{
    if (!m_document || newLines.isEmpty() || m_document->lineCount() <= 0)
        return false;
    startLine = qBound(0, startLine, m_document->lineCount() - 1);
    endLine = qBound(startLine, endLine, m_document->lineCount() - 1);
    const qint64 startOffset = m_document->lineStart(startLine);
    const qint64 endOffset = m_document->lineStart(endLine) + m_document->lineText(endLine).size();
    const int targetIndex = qBound(0, targetLineOffset, newLines.size() - 1);
    qint64 targetRel = 0;
    for (int i = 0; i < targetIndex; ++i)
        targetRel += newLines.at(i).size() + 1;
    targetRel += markdownTableCellCaretOffset(newLines.at(targetIndex), targetColumn);
    const QString replacement = newLines.join(QLatin1Char('\n'));

    m_suppressAutoEnsure = true;
    m_document->edit(startOffset, endOffset - startOffset, replacement);
    m_suppressAutoEnsure = false;
    m_cursor = qBound<qint64>(0, startOffset + targetRel, m_document->length());
    m_anchor = m_cursor;
    m_preedit.clear();
    m_completionSuppressed = false;
    invalidateLineLayout();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
    return true;
}

bool EditorItem::createTable(int columns, int rows)
{
    if (!tableEditingAvailable() || columns < 1 || columns > 10 || rows < 0 || rows > 20)
        return false;
    return insertTableBlock(MarkdownTable::formattedEmpty(columns, rows));
}

bool EditorItem::insertTableBlock(const QStringList &tableLines)
{
    if (!tableEditingAvailable() || tableLines.isEmpty())
        return false;
    const QString tableBlock = tableLines.join(QLatin1Char('\n'));
    const QStringList lines = documentLines();
    const qint64 selStart = selectionStart();
    const qint64 selEnd = selectionEnd();

    qint64 editPos = 0;
    qint64 removeLength = 0;
    QString inserted;
    int blockOffset = 0;
    if (selStart != selEnd) {
        editPos = selStart;
        removeLength = selEnd - selStart;
        inserted = tableBlock;
    } else {
        const int line = qBound(0, m_document->lineForOffset(m_cursor),
                                qMax(0, m_document->lineCount() - 1));
        const QString current = lines.value(line);
        if (current.trimmed().isEmpty()) {
            editPos = m_document->lineStart(line);
            removeLength = current.size();
            QString prefix;
            QString suffix;
            if (line > 0 && !lines.value(line - 1).trimmed().isEmpty())
                prefix = QStringLiteral("\n");
            if (line + 1 < lines.size()) {
                if (!lines.value(line + 1).trimmed().isEmpty())
                    suffix = QStringLiteral("\n");
            } else if (line > 0 && m_document->length() > 0
                       && m_document->slice(m_document->length() - 1, 1) == QStringLiteral("\n")) {
                suffix = QStringLiteral("\n");
            }
            inserted = prefix + tableBlock + suffix;
            blockOffset = prefix.size();
        } else {
            editPos = m_document->lineStart(line);
            QString prefix;
            if (line > 0 && !lines.value(line - 1).trimmed().isEmpty())
                prefix = QStringLiteral("\n");
            inserted = prefix + tableBlock + QStringLiteral("\n\n");
            blockOffset = prefix.size();
        }
    }

    const qint64 cursorInBlock = blockOffset
                                 + markdownTableCellCaretOffset(tableLines.first(), 0);
    m_suppressAutoEnsure = true;
    m_document->edit(editPos, removeLength, inserted);
    m_suppressAutoEnsure = false;
    m_cursor = qBound<qint64>(0, editPos + cursorInBlock, m_document->length());
    m_anchor = m_cursor;
    m_preedit.clear();
    m_completionSuppressed = false;
    invalidateLineLayout();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
    return true;
}

bool EditorItem::insertTableRowAbove(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    if (isSeparator || logicalRow <= 0)
        return false;
    const int columns = table.columns();
    MarkdownTableRow newRow;
    newRow.prefix = table.header.prefix;
    newRow.suffix = table.header.suffix;
    newRow.leadingPipe = table.header.leadingPipe;
    newRow.trailingPipe = table.header.trailingPipe;
    newRow.hasPipe = true;
    for (int c = 0; c < columns; ++c)
        newRow.cells.append(MarkdownTableCell{QStringLiteral("  ")});
    const int dataIndex = logicalRow - 1;
    table.rows.insert(dataIndex, newRow);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, 2 + dataIndex,
                               targetColumn);
}

bool EditorItem::insertTableRowBelow(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    const int columns = table.columns();
    MarkdownTableRow newRow;
    newRow.prefix = table.header.prefix;
    newRow.suffix = table.header.suffix;
    newRow.leadingPipe = table.header.leadingPipe;
    newRow.trailingPipe = table.header.trailingPipe;
    newRow.hasPipe = true;
    for (int c = 0; c < columns; ++c)
        newRow.cells.append(MarkdownTableCell{QStringLiteral("  ")});
    const int dataIndex = (isSeparator || logicalRow <= 0) ? 0 : logicalRow;
    table.rows.insert(dataIndex, newRow);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, 2 + dataIndex,
                               targetColumn);
}

bool EditorItem::deleteTableRow(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    if (isSeparator || logicalRow <= 0)
        return false;
    const int dataIndex = logicalRow - 1;
    if (dataIndex < 0 || dataIndex >= table.rows.size())
        return false;
    table.rows.removeAt(dataIndex);
    int targetLineOffset = 0;
    if (!table.rows.isEmpty())
        targetLineOffset = 2 + qMin(dataIndex, table.rows.size() - 1);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, targetLineOffset,
                               targetColumn);
}

bool EditorItem::insertTableColumnLeft(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    const int insertAt = targetColumn;
    auto insertRowCell = [&](MarkdownTableRow *row) {
        if (!row)
            return;
        if (insertAt > row->cells.size()) {
            while (row->cells.size() < insertAt)
                row->cells.append(MarkdownTableCell{QStringLiteral("  ")});
        }
        row->cells.insert(insertAt, MarkdownTableCell{QStringLiteral("  ")});
    };
    insertRowCell(&table.header);
    if (insertAt <= table.separator.cells.size()) {
        table.separator.cells.insert(insertAt, MarkdownTableCell{QStringLiteral(":---:")});
    } else {
        while (table.separator.cells.size() < insertAt)
            table.separator.cells.append(MarkdownTableCell{QStringLiteral("  ")});
        table.separator.cells.insert(insertAt, MarkdownTableCell{QStringLiteral(":---:")});
    }
    for (MarkdownTableRow &row : table.rows)
        insertRowCell(&row);
    const int targetLineOffset = isSeparator ? 0 : (logicalRow == 0 ? 0 : logicalRow + 1);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, targetLineOffset,
                               insertAt);
}

bool EditorItem::insertTableColumnRight(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    const int insertAt = targetColumn + 1;
    auto insertRowCell = [&](MarkdownTableRow *row) {
        if (!row)
            return;
        if (insertAt > row->cells.size()) {
            while (row->cells.size() < insertAt)
                row->cells.append(MarkdownTableCell{QStringLiteral("  ")});
        }
        row->cells.insert(insertAt, MarkdownTableCell{QStringLiteral("  ")});
    };
    insertRowCell(&table.header);
    if (insertAt <= table.separator.cells.size()) {
        table.separator.cells.insert(insertAt, MarkdownTableCell{QStringLiteral(":---:")});
    } else {
        while (table.separator.cells.size() < insertAt)
            table.separator.cells.append(MarkdownTableCell{QStringLiteral("  ")});
        table.separator.cells.insert(insertAt, MarkdownTableCell{QStringLiteral(":---:")});
    }
    for (MarkdownTableRow &row : table.rows)
        insertRowCell(&row);
    const int targetLineOffset = isSeparator ? 0 : (logicalRow == 0 ? 0 : logicalRow + 1);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, targetLineOffset,
                               insertAt);
}

bool EditorItem::deleteTableColumn(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    if (table.columns() <= 1)
        return false;
    const int removeAt = targetColumn;
    auto removeFromRow = [&](MarkdownTableRow *row) {
        if (row && removeAt >= 0 && removeAt < row->cells.size())
            row->cells.removeAt(removeAt);
    };
    removeFromRow(&table.header);
    removeFromRow(&table.separator);
    for (MarkdownTableRow &row : table.rows)
        removeFromRow(&row);
    const int newColumns = table.columns();
    const int newColumn = qBound(0, removeAt < newColumns ? removeAt : removeAt - 1,
                                 qMax(0, newColumns - 1));
    const int targetLineOffset = isSeparator ? 0 : (logicalRow == 0 ? 0 : logicalRow + 1);
    const QStringList newLines = table.serializeLines();
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, targetLineOffset,
                               newColumn);
}

bool EditorItem::formatTable(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    const QStringList newLines = table.formattedLines();
    if (newLines.isEmpty())
        return false;
    const int targetLineOffset = isSeparator ? 0 : (logicalRow == 0 ? 0 : logicalRow + 1);
    return applyTableLinesEdit(table.startLine, table.endLine, newLines, targetLineOffset,
                               targetColumn);
}

bool EditorItem::deleteTable(int line, int column)
{
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    int targetColumn = 0;
    if (!resolveTableCommand(line, column, &table, &logicalRow, &isSeparator, &targetColumn))
        return false;
    const int startLine = table.startLine;
    const int endLine = table.endLine;
    const qint64 startOffset = m_document->lineStart(startLine);
    qint64 endOffset = m_document->lineStart(endLine) + m_document->lineText(endLine).size();
    if (endLine + 1 < m_document->lineCount())
        endOffset = m_document->lineStart(endLine + 1);

    m_suppressAutoEnsure = true;
    m_document->edit(startOffset, endOffset - startOffset, QString());
    m_suppressAutoEnsure = false;
    m_cursor = qBound<qint64>(0, startOffset, m_document->length());
    m_anchor = m_cursor;
    m_preedit.clear();
    m_completionSuppressed = false;
    invalidateLineLayout();
    ensureCursorVisible();
    updateCursorMetrics();
    restartBlink();
    update();
    return true;
}

int EditorItem::tableDeletionAction(bool backward) const
{
    if (!tableEditingAvailable() || !m_document)
        return -1;
    const int sourceLine = m_document->lineForOffset(m_cursor);
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    if (!findTableAtLineFast(sourceLine, &table, &logicalRow, &isSeparator))
        return -1;
    if (isSeparator)
        return 0;
    const QString rawLine = m_document->lineText(sourceLine);
    const int sourceColumn = static_cast<int>(m_cursor - m_document->lineStart(sourceLine));
    const QVector<QPair<int, int>> ranges = tableCellContentRanges(rawLine);
    if (ranges.isEmpty())
        return 0;
    int column = markdownTableCellColumnAt(rawLine, sourceColumn);
    column = qBound(0, column, ranges.size() - 1);
    const QPair<int, int> range = ranges.at(column);
    if (range.first >= range.second)
        return 0;
    if (backward)
        return (sourceColumn > range.first && sourceColumn <= range.second) ? 1 : 0;
    return (sourceColumn >= range.first && sourceColumn < range.second) ? 1 : 0;
}

bool EditorItem::tableCellAtPoint(const QPointF &point, int tableStartLine, int *row,
                                  int *column) const
{
    if (!m_document || !m_markdownPreview || !m_markdownPreview->hasData())
        return false;
    if (tableStartLine < 0 || tableStartLine >= m_markdownPreview->lineCount())
        return false;
    const MarkdownLine &header = m_markdownPreview->line(tableStartLine);
    if (header.blockIndex < 0)
        return false;
    const MarkdownBlock &block = m_markdownPreview->block(header.blockIndex);
    if (block.kind != MarkdownBlockKind::Table)
        return false;
    const QVector<qreal> widths = markdownTableColumnWidths(block);
    if (widths.isEmpty())
        return false;

    const qreal contentY = point.y() - topPadding() + m_scrollY;
    int lineIndex = lineAtContentY(contentY);
    lineIndex = qBound(block.startLine, lineIndex, block.endLine);
    int logicalRow = 0;
    if (lineIndex > block.startLine + 1)
        logicalRow = lineIndex - block.startLine - 1;
    const int maxRow = block.endLine > block.startLine + 1
            ? block.endLine - block.startLine - 1 : 0;
    logicalRow = qBound(0, logicalRow, maxRow);

    int col = 0;
    qreal colX = textLeft() - m_xOffset;
    while (col + 1 < widths.size() && point.x() > colX + widths.at(col)) {
        colX += widths.at(col);
        ++col;
    }
    col = qBound(0, col, widths.size() - 1);
    if (row)
        *row = logicalRow;
    if (column)
        *column = col;
    return true;
}

bool EditorItem::resolveTableSelection(MarkdownTable *table, int *minRow, int *maxRow,
                                       int *minCol, int *maxCol, bool *wholeTable) const
{
    if (!m_tableSelectionActive || !m_document)
        return false;
    const QStringList lines = documentLines();
    MarkdownTable found;
    if (!findMarkdownTableAtLine(lines, m_tableSelectionStartLine, &found))
        return false;
    if (found.startLine != m_tableSelectionStartLine
        || found.endLine != m_tableSelectionEndLine) {
        return false;
    }
    const int cols = found.columns();
    if (cols <= 0)
        return false;
    const int rowCount = 1 + found.rows.size();
    const int row1 = qBound(0, m_tableSelectionAnchorRow, rowCount - 1);
    const int row2 = qBound(0, m_tableSelectionFocusRow, rowCount - 1);
    const int col1 = qBound(0, m_tableSelectionAnchorCol, cols - 1);
    const int col2 = qBound(0, m_tableSelectionFocusCol, cols - 1);
    const int loRow = qMin(row1, row2);
    const int hiRow = qMax(row1, row2);
    const int loCol = qMin(col1, col2);
    const int hiCol = qMax(col1, col2);
    if (table)
        *table = found;
    if (minRow)
        *minRow = loRow;
    if (maxRow)
        *maxRow = hiRow;
    if (minCol)
        *minCol = loCol;
    if (maxCol)
        *maxCol = hiCol;
    if (wholeTable) {
        *wholeTable = loRow == 0 && hiRow == rowCount - 1
                      && loCol == 0 && hiCol == cols - 1;
    }
    return true;
}

void EditorItem::clearTableSelection()
{
    if (!m_tableSelectionActive)
        return;
    m_tableSelectionActive = false;
    updateCursorMetrics();
    restartBlink();
    update();
}

bool EditorItem::copyTableSelection() const
{
    MarkdownTable table;
    int minRow = 0;
    int maxRow = 0;
    int minCol = 0;
    int maxCol = 0;
    bool wholeTable = false;
    if (!resolveTableSelection(&table, &minRow, &maxRow, &minCol, &maxCol, &wholeTable))
        return false;
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return true;

    const int copyMinRow = wholeTable ? 0 : minRow;
    const int copyMaxRow = wholeTable ? static_cast<int>(table.rows.size()) : maxRow;
    const int copyMinCol = wholeTable ? 0 : minCol;
    const int copyMaxCol = wholeTable ? table.columns() - 1 : maxCol;
    QVector<QStringList> grid;
    QStringList gridTextRows;
    for (int rowIndex = copyMinRow; rowIndex <= copyMaxRow; ++rowIndex) {
        const MarkdownTableRow *row = nullptr;
        if (rowIndex == 0)
            row = &table.header;
        else if (rowIndex - 1 < table.rows.size())
            row = &table.rows.at(rowIndex - 1);
        QStringList values;
        for (int col = copyMinCol; col <= copyMaxCol; ++col) {
            const QString value = (row && col < row->cells.size())
                    ? row->cells.at(col).text() : QString();
            values.append(value);
        }
        grid.append(values);
        gridTextRows.append(values.join(QLatin1Char('\t')));
    }

    QString text;
    if (wholeTable) {
        QStringList lines;
        for (int line = table.startLine; line <= table.endLine; ++line)
            lines.append(m_document->lineText(line));
        text = lines.join(QLatin1Char('\n'));
    } else {
        text = gridTextRows.join(QLatin1Char('\n'));
    }
    setTableClipboard(clipboard, text, grid);
    return true;
}

bool EditorItem::deleteTableSelection()
{
    MarkdownTable table;
    int minRow = 0;
    int maxRow = 0;
    int minCol = 0;
    int maxCol = 0;
    bool wholeTable = false;
    if (!resolveTableSelection(&table, &minRow, &maxRow, &minCol, &maxCol, &wholeTable)) {
        clearTableSelection();
        return false;
    }
    if (wholeTable) {
        const qint64 start = m_document->lineStart(table.startLine);
        const qint64 end = m_document->lineStart(table.endLine)
                           + m_document->lineText(table.endLine).size();
        m_tableSelectionActive = false;
        m_suppressAutoEnsure = true;
        m_document->edit(start, end - start, QString());
        m_suppressAutoEnsure = false;
        m_cursor = qBound<qint64>(0, start, m_document->length());
        m_anchor = m_cursor;
        m_preedit.clear();
        invalidateLineLayout();
        ensureCursorVisible();
        updateCursorMetrics();
        restartBlink();
        update();
        return true;
    }

    for (int rowIndex = minRow; rowIndex <= maxRow; ++rowIndex) {
        MarkdownTableRow *row = nullptr;
        if (rowIndex == 0)
            row = &table.header;
        else if (rowIndex - 1 < table.rows.size())
            row = &table.rows[rowIndex - 1];
        if (!row)
            continue;
        for (int col = minCol; col <= maxCol && col < row->cells.size(); ++col) {
            MarkdownTableCell &cell = row->cells[col];
            if (cell.raw.isEmpty())
                cell.raw = QStringLiteral(" ");
            else
                cell.raw = QString(cell.raw.size(), QLatin1Char(' '));
        }
    }
    const int anchorRow = qBound(minRow, maxRow, m_tableSelectionAnchorRow);
    const int anchorCol = qBound(minCol, maxCol, m_tableSelectionAnchorCol);
    const int targetLineOffset = anchorRow == 0 ? 0 : anchorRow + 1;
    m_tableSelectionActive = false;
    return applyTableLinesEdit(table.startLine, table.endLine, table.serializeLines(),
                               targetLineOffset, anchorCol);
}

bool EditorItem::cutTableSelection()
{
    if (!m_tableSelectionActive)
        return false;
    if (!copyTableSelection()) {
        clearTableSelection();
        return false;
    }
    return deleteTableSelection();
}

bool EditorItem::pasteTableSelection()
{
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard)
        return m_tableSelectionActive;
    const QMimeData *mime = clipboard->mimeData();
    const bool hasGridMarker = mime
            && mime->hasFormat(TableCellsMime);
    QVector<QStringList> grid;
    if (hasGridMarker)
        grid = decodeTableGrid(mime->data(TableCellsMime));

    MarkdownTable table;
    int minRow = 0;
    int maxRow = 0;
    int minCol = 0;
    int maxCol = 0;
    bool wholeTable = false;
    bool haveSelection = resolveTableSelection(&table, &minRow, &maxRow, &minCol, &maxCol,
                                               &wholeTable);
    int startRow = 0;
    int startCol = 0;
    if (!haveSelection) {
        if (!hasGridMarker || !tableEditingAvailable() || !m_document)
            return false;
        const int sourceLine = m_document->lineForOffset(m_cursor);
        const QStringList lines = documentLines();
        int logicalRow = 0;
        bool isSeparator = false;
        if (!findMarkdownTableAtLine(lines, sourceLine, &table, &logicalRow, &isSeparator))
            return false;
        if (table.columns() <= 0)
            return false;
        const QString rawLine = m_document->lineText(sourceLine);
        const int sourceColumn = static_cast<int>(m_cursor - m_document->lineStart(sourceLine));
        int column = markdownTableCellColumnAt(rawLine, sourceColumn);
        column = qBound(0, column, table.columns() - 1);
        startRow = isSeparator ? 0 : logicalRow;
        startCol = column;
    } else {
        startRow = wholeTable ? 0 : minRow;
        startCol = wholeTable ? 0 : minCol;
    }

    QString text = clipboard->text();
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    if (!hasGridMarker) {
        if (!haveSelection)
            return false;
        if (text.isEmpty())
            return true;
        if (wholeTable) {
            const QStringList clipboardLines = text.split(QLatin1Char('\n'));
            if (!findMarkdownTables(clipboardLines).isEmpty()) {
                const qint64 start = m_document->lineStart(table.startLine);
                const qint64 end = m_document->lineStart(table.endLine)
                                   + m_document->lineText(table.endLine).size();
                m_tableSelectionActive = false;
                m_suppressAutoEnsure = true;
                m_document->edit(start, end - start, text);
                m_suppressAutoEnsure = false;
                m_cursor = qBound<qint64>(0, start + text.size(), m_document->length());
                m_anchor = m_cursor;
                m_preedit.clear();
                invalidateLineLayout();
                ensureCursorVisible();
                updateCursorMetrics();
                restartBlink();
                update();
                return true;
            }
        }
        grid = tableGridFromText(text);
    }
    if (grid.isEmpty())
        return true;
    fillTableGrid(&table, grid, startRow, startCol);
    const int targetLineOffset = startRow == 0 ? 0 : startRow + 1;
    m_tableSelectionActive = false;
    return applyTableLinesEdit(table.startLine, table.endLine, table.serializeLines(),
                               targetLineOffset, startCol);
}

bool EditorItem::handleTableNavigation(int key, bool shift)
{
    if (!tableEditingAvailable() || !m_document)
        return false;
    if (key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
        shift = true;
    }
    const int sourceLine = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(sourceLine);
    const int sourceColumn = static_cast<int>(m_cursor - lineStart);
    MarkdownTable table;
    int logicalRow = 0;
    bool isSeparator = false;
    if (!findTableAtLineFast(sourceLine, &table, &logicalRow, &isSeparator))
        return false;
    const int columns = table.columns();
    if (columns <= 0)
        return false;
    int column = markdownTableCellColumnAt(m_document->lineText(sourceLine), sourceColumn);
    column = qBound(0, column, columns - 1);
    int row = isSeparator ? 0 : logicalRow;
    const int rowCount = 1 + table.rows.size();

    const auto moveToCell = [&](int targetRow, int targetColumn) {
        const int line = targetRow == 0 ? table.startLine : table.startLine + 1 + targetRow;
        if (!m_document || line < 0 || line >= m_document->lineCount())
            return;
        const QString raw = m_document->lineText(line);
        const int offset = markdownTableCellCaretOffset(raw, targetColumn);
        setCaret(m_document->lineStart(line) + offset, false);
    };

    if (key == Qt::Key_Tab) {
        if (shift) {
            if (column > 0)
                moveToCell(row, column - 1);
            else if (row > 0)
                moveToCell(row - 1, columns - 1);
            return true;
        }
        if (column + 1 < columns) {
            moveToCell(row, column + 1);
        } else if (row + 1 < rowCount) {
            moveToCell(row + 1, 0);
        }
        return true;
    }

    if (key == Qt::Key_Up || key == Qt::Key_Down) {
        if (key == Qt::Key_Up) {
            if (row > 0)
                moveToCell(row - 1, column);
        } else if (row + 1 < rowCount) {
            moveToCell(row + 1, column);
        }
        return true;
    }

    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (shift) {
            if (row > 0)
                moveToCell(row - 1, column);
            return true;
        }
        if (row + 1 < rowCount) {
            moveToCell(row + 1, column);
            return true;
        }
        MarkdownTableRow newRow;
        newRow.prefix = table.header.prefix;
        newRow.suffix = table.header.suffix;
        newRow.leadingPipe = table.header.leadingPipe;
        newRow.trailingPipe = table.header.trailingPipe;
        newRow.hasPipe = true;
        for (int c = 0; c < columns; ++c)
            newRow.cells.append(MarkdownTableCell{QStringLiteral("  ")});
        const int dataIndex = table.rows.size();
        table.rows.append(newRow);
        const QStringList newLines = table.serializeLines();
        return applyTableLinesEdit(table.startLine, table.endLine, newLines, 2 + dataIndex,
                                   column);
    }
    return false;
}

void EditorItem::finishImageResize()
{
    if (!m_resize.active)
        return;
    const ResizeState state = m_resize;
    m_resize = ResizeState();
    if (state.width <= 0)
        return;
    replaceDocumentRange(state.line, state.sourceStart, state.sourceLength,
                         resizedImageLink(state.linkText, state.kind, state.width, state.height));
}

int EditorItem::contextImageWidth() const
{
    return m_contextImage.width;
}

int EditorItem::contextImageHeight() const
{
    return m_contextImage.height;
}

QString EditorItem::contextImageTarget() const
{
    return m_contextImage.target;
}

bool EditorItem::contextImageIsWiki() const
{
    return m_contextImage.wiki;
}

bool EditorItem::contextImageHasError() const
{
    return m_contextImage.error;
}

bool EditorItem::contextImageCanFix() const
{
    return m_contextImage.valid && m_contextImage.canFix;
}

int EditorItem::contextImageLine() const
{
    return m_contextImage.line;
}

int EditorItem::contextImageColumn() const
{
    return m_contextImage.sourceStart;
}

int EditorItem::contextImageLength() const
{
    return m_contextImage.sourceLength;
}

QString EditorItem::contextImageLinkText() const
{
    return m_contextImage.linkText;
}

QString EditorItem::contextImageAlt() const
{
    return m_contextImage.alt;
}

void EditorItem::replaceContextImageTarget(const QString &newTarget)
{
    if (!m_contextImage.valid || !m_contextImage.canFix)
        return;
    const QString link = rebuiltImageLink(m_contextImage, newTarget);
    if (link.isEmpty())
        return;
    replaceDocumentRange(m_contextImage.line, m_contextImage.sourceStart,
                         m_contextImage.sourceLength, link);
    m_contextImage = ContextImage();
}

void EditorItem::applyContextImageSize(int width, int height)
{
    if (!m_contextImage.valid || !m_contextImage.canResize || m_contextImage.error)
        return;
    if (width == 0 && height == 0) {
        // Reset to natural size.
    } else if (width < 1 || width > ImageUtils::MaxDisplaySide || height < 0
               || height > ImageUtils::MaxDisplaySide) {
        return;
    }
    const QString link = resizedImageLink(m_contextImage.linkText, m_contextImage.kind,
                                         width, height);
    if (link.isEmpty())
        return;
    replaceDocumentRange(m_contextImage.line, m_contextImage.sourceStart,
                         m_contextImage.sourceLength, link);
    m_contextImage = ContextImage();
}

bool EditorItem::markdownInteractiveAt(const QPointF &point) const
{
    if (!m_document || !m_markdownPreview || !previewActive() || !markdownUsable())
        return false;
    const qreal contentY = point.y() - topPadding() + m_scrollY;
    const int lineIndex = lineAtContentY(contentY);
    const QSet<int> active = activeMarkdownBlocks();
    if (!lineRenderedNow(lineIndex, active))
        return false;
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (line.blockIndex < 0)
        return false;
    const MarkdownBlock &block = m_markdownPreview->block(line.blockIndex);
    const qreal rowHeight = lineHeightAt(lineIndex);
    if (rowHeight <= 0.0)
        return false;
    const qreal rowTop = lineY(lineIndex);
    if (point.y() < rowTop || point.y() > rowTop + rowHeight)
        return false;
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task) {
        if (point.x() >= startX && point.x() <= startX + 3.0 * charW)
            return true;
        startX += 3.0 * charW;
    }
    if (block.kind == MarkdownBlockKind::Table) {
        const QVector<qreal> widths = markdownTableColumnWidths(block);
        if (widths.isEmpty())
            return false;
        int col = 0;
        qreal colX = textLeft() - m_xOffset;
        while (col + 1 < widths.size() && point.x() > colX + widths.at(col)) {
            colX += widths.at(col);
            ++col;
        }
        const QVector<MarkdownRun> cellRuns = line.tableCells.value(col);
        if (cellRuns.isEmpty())
            return false;
        MarkdownLine cellLine;
        cellLine.runs = cellRuns;
        cellLine.align = block.tableAligns.value(col, 0);
        const qreal inner = qMax<qreal>(20.0, widths.value(col) - 2.0 * TableCellPadding);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
                cellLine, lineIndex, colX + TableCellPadding, inner, line.tableHeader, true);
        if (rows.isEmpty())
            return false;
        const qreal cellTop = rowTop + 5.0;
        const int rowIndex = qBound(0,
                static_cast<int>(std::floor((point.y() - cellTop) / m_lineHeight)),
                rows.size() - 1);
        for (const MarkdownRunLayout &layout : rows.at(rowIndex).layouts) {
            if (layout.runIndex < 0 || layout.runIndex >= cellRuns.size())
                continue;
            if (point.x() < layout.x || point.x() > layout.x + layout.width)
                continue;
            const MarkdownRun &run = cellRuns.at(layout.runIndex);
            if ((run.style & (MdStyleWiki | MdStyleEmbed)) && !run.url.isEmpty())
                return true;
            if (!run.url.isEmpty())
                return true;
        }
        return false;
    }
    if (line.runs.isEmpty())
        return false;
    QVector<MarkdownRunLayout> layouts;
    if (markdownBlockWraps(block)) {
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, lineIndex, startX, available,
                                                                   false, true);
        if (!rows.isEmpty()) {
            const int rowIndex = markdownRowIndexAt(lineIndex, rows, point.y() - rowTop);
            layouts = rows.at(rowIndex).layouts;
        }
    } else {
        layouts = layoutMarkdownRuns(line, lineIndex, startX, false, true);
    }
    for (const MarkdownRunLayout &layout : layouts) {
        if (layout.runIndex < 0 || layout.runIndex >= line.runs.size())
            continue;
        if (point.x() < layout.x || point.x() > layout.x + layout.width)
            continue;
        const MarkdownRun &run = line.runs.at(layout.runIndex);
        if ((run.style & (MdStyleWiki | MdStyleEmbed)) && !run.url.isEmpty())
            return true;
        if (!run.url.isEmpty())
            return true;
    }
    return false;
}

bool EditorItem::tryOpenMarkdownLink(int lineIndex, const QPointF &point)
{
    if (!m_markdownPreview || lineIndex < 0 || lineIndex >= m_markdownPreview->lineCount())
        return false;
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (line.blockIndex < 0)
        return false;
    const MarkdownBlock &block = m_markdownPreview->block(line.blockIndex);
    const qreal charW = markdownCharWidth();
    auto openRunAt = [&](const QVector<MarkdownRun> &runs,
                         const QVector<MarkdownRunLayout> &layouts) {
        for (const MarkdownRunLayout &layout : layouts) {
            if (point.x() < layout.x || point.x() > layout.x + layout.width)
                continue;
            const MarkdownRun &run = runs.at(layout.runIndex);
            if (run.imageKind != MarkdownImageKind::None)
                continue;
            if (run.style & (MdStyleWiki | MdStyleEmbed)) {
                if (!run.url.isEmpty()) {
                    emit noteLinkActivated(run.url);
                    return true;
                }
                continue;
            }
            if (run.url.isEmpty())
                continue;
            const QUrl url(run.url);
            const QString scheme = url.scheme().toLower();
            if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")
                || scheme == QStringLiteral("mailto")) {
                QDesktopServices::openUrl(url);
                return true;
            }
        }
        return false;
    };

    if (block.kind == MarkdownBlockKind::Table) {
        QVector<qreal> widths = markdownTableColumnWidths(block);
        const int cols = qMax(widths.size(), line.tableCells.size());
        if (cols <= 0)
            return false;
        while (widths.size() < cols)
            widths.append(qMax<qreal>(56.0, m_fontPixelSize * 4.5));
        const qreal startX = textLeft() - m_xOffset;
        const qreal tableTop = lineY(lineIndex) + 5.0;
        qreal colX = startX;
        for (int c = 0; c < cols; ++c) {
            const qreal colWidth = widths.at(c);
            const QVector<MarkdownRun> cellRuns = line.tableCells.value(c);
            if (!cellRuns.isEmpty()) {
                MarkdownLine cellLine;
                cellLine.runs = cellRuns;
                cellLine.align = block.tableAligns.value(c, 0);
                const qreal inner = qMax<qreal>(20.0, colWidth - 2.0 * TableCellPadding);
                const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
                        cellLine, lineIndex, colX + TableCellPadding, inner, line.tableHeader, true);
                if (!rows.isEmpty()) {
                    const int rowIndex = qBound(0,
                            static_cast<int>(std::floor((point.y() - tableTop) / m_lineHeight)),
                            rows.size() - 1);
                    if (openRunAt(cellRuns, rows.at(rowIndex).layouts))
                        return true;
                }
            }
            colX += colWidth;
        }
        return false;
    }
    if (line.runs.isEmpty())
        return false;
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    if (markdownBlockWraps(block)) {
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, lineIndex, startX, available,
                                                                   false, true);
        if (!rows.isEmpty()) {
            const qreal rowTop = lineY(lineIndex);
            const int rowIndex = markdownRowIndexAt(lineIndex, rows, point.y() - rowTop);
            return openRunAt(line.runs, rows.at(rowIndex).layouts);
        }
        return false;
    }
    const auto layouts = layoutMarkdownRuns(line, lineIndex, startX, false, true);
    return openRunAt(line.runs, layouts);
}

bool EditorItem::tryOpenRawNoteLink(int lineIndex, const QPointF &point)
{
    if (!m_document || lineIndex < 0 || lineIndex >= m_document->lineCount())
        return false;
    const QString raw = m_document->lineText(lineIndex);
    if (!raw.contains(QStringLiteral("[[")))
        return false;
    const qreal charW = qMax<qreal>(1.0, markdownCharWidth());
    const int clickColumn = qBound(0,
                                   static_cast<int>(std::lround((point.x() - (textLeft() - m_xOffset)) / charW)),
                                   raw.size());
    QString masked = raw;
    int i = 0;
    while (i < masked.size()) {
        if (masked.at(i) != QLatin1Char('`')) {
            ++i;
            continue;
        }
        int fenceEnd = i;
        while (fenceEnd < masked.size() && masked.at(fenceEnd) == QLatin1Char('`'))
            ++fenceEnd;
        const int fenceLen = fenceEnd - i;
        int close = -1;
        int j = fenceEnd;
        while (j < masked.size()) {
            if (masked.at(j) == QLatin1Char('`')) {
                int k = j;
                while (k < masked.size() && masked.at(k) == QLatin1Char('`'))
                    ++k;
                if (k - j == fenceLen) {
                    close = j;
                    break;
                }
                j = k;
            } else {
                ++j;
            }
        }
        if (close < 0) {
            i = fenceEnd;
            continue;
        }
        for (int k = i; k < close + fenceLen; ++k)
            masked[k] = QLatin1Char(' ');
        i = close + fenceLen;
    }
    static const QRegularExpression re(QStringLiteral("!?\\[\\[([^\\[\\]\\n]+)\\]\\]"));
    auto it = re.globalMatch(masked);
    while (it.hasNext()) {
        const auto match = it.next();
        if (clickColumn < match.capturedStart(0) || clickColumn > match.capturedEnd(0))
            continue;
        const QString inner = match.captured(1).trimmed();
        if (inner.isEmpty())
            continue;
        emit noteLinkActivated(inner);
        return true;
    }
    return false;
}

bool EditorItem::tryToggleMarkdownTask(int lineIndex, const QPointF &point)
{
    if (!m_document || !m_markdownPreview)
        return false;
    const MarkdownLine &line = m_markdownPreview->line(lineIndex);
    if (!line.task)
        return false;
    const qreal rowTop = lineY(lineIndex);
    const qreal rowHeight = lineHeightAt(lineIndex);
    if (point.y() < rowTop || point.y() > rowTop + rowHeight)
        return false;
    const qreal charW = markdownCharWidth();
    const qreal left = textLeft() - m_xOffset + line.indentChars * charW;
    if (point.x() < left || point.x() > left + 3.0 * charW)
        return false;
    bool checked = false;
    const int column = m_markdownPreview->taskToggleColumn(lineIndex, &checked);
    if (column < 0)
        return false;
    const qint64 offset = m_document->lineStart(lineIndex) + column;
    const QString replacement = checked ? QStringLiteral(" ") : QStringLiteral("x");
    if (m_document->slice(offset, 1) != replacement) {
        m_suppressAutoEnsure = true;
        m_document->edit(offset, 1, replacement);
        m_suppressAutoEnsure = false;
    }
    return true;
}

void EditorItem::paint(QPainter *painter)
{
    painter->fillRect(boundingRect(), m_backgroundColor);
    if (!m_document)
        return;

    painter->setFont(m_font);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    if (previewActive() && m_markdownPreview)
        m_markdownPreview->ensureParsed();
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_markdownPreview->lineCount() == m_document->lineCount();
    ensureLineLayout();
    const int firstLine = qMax(0, lineAtContentY(m_scrollY - topPadding()) - 1);
    const int lastLine = qMin(m_document->lineCount() - 1,
                              lineAtContentY(m_scrollY + height() - topPadding()) + 1);
    if (m_highlighter && lastLine >= firstLine)
        m_highlighter->requestLines(firstLine, lastLine);
    QSet<int> activeBlocks;
    if (preview)
        activeBlocks = activeMarkdownBlocks();
    const qint64 selStart = selectionStart();
    const qint64 selEnd = selectionEnd();
    const int caretLine = m_document->lineForOffset(m_cursor);
    const qreal gutter = gutterWidth();
    const QFontMetricsF metrics(m_font);

    painter->save();
    painter->setClipRect(QRectF(gutter, 0.0, qMax<qreal>(0.0, width() - gutter), height()));
    const qreal fieldLeft = textLeft() - m_xOffset - 8.0;
    const qreal fieldWidth = qMax<qreal>(0.0, width() - gutter - leftPadding() - rightPadding() + 16.0);
    for (int line = firstLine; line <= lastLine; ++line) {
        const qreal actualHeight = lineHeightAt(line);
        if (actualHeight <= 0.0)
            continue;
        const qreal rowHeight = qMax(m_lineHeight, actualHeight);
        const qreal y = lineY(line);
        if (y + rowHeight <= 0.0 || y > height())
            continue;
        const bool rendered = preview && lineRenderedNow(line, activeBlocks);
        if (rendered) {
            const MarkdownLine &ml = m_markdownPreview->line(line);
            const MarkdownBlock &mb = m_markdownPreview->block(ml.blockIndex);
            if (mb.kind == MarkdownBlockKind::Callout) {
                const QColor color = previewRoleColor(mb.calloutColor);
                painter->fillRect(QRectF(fieldLeft, y, fieldWidth, rowHeight),
                                  QColor::fromRgbF(color.redF(), color.greenF(), color.blueF(), 0.12));
                painter->fillRect(QRectF(textLeft() - m_xOffset, y + 1.0, 2.0, rowHeight - 2.0), color);
            } else if (mb.kind == MarkdownBlockKind::BlockQuote) {
                painter->fillRect(QRectF(textLeft() - m_xOffset, y + 1.0, 2.0, rowHeight - 2.0),
                                  QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                                   m_foregroundColor.blueF(), 0.25));
            } else if (mb.kind == MarkdownBlockKind::CodeBlock) {
                const bool fenceEnd = mb.codeFenced && line == mb.endLine && line > mb.startLine;
                const bool fenceStart = mb.codeFenced && line == mb.startLine;
                if (!fenceEnd) {
                    const QRectF codeRect(fieldLeft, y, fieldWidth, rowHeight);
                    const qreal alpha = fenceStart ? 0.07 : 0.05;
                    painter->fillRect(codeRect, QColor::fromRgbF(m_foregroundColor.redF(),
                                                                 m_foregroundColor.greenF(),
                                                                 m_foregroundColor.blueF(), alpha));
                }
            } else if (mb.kind == MarkdownBlockKind::Frontmatter) {
                painter->fillRect(QRectF(fieldLeft, y, fieldWidth, rowHeight),
                                  QColor::fromRgbF(m_foregroundColor.redF(),
                                                   m_foregroundColor.greenF(),
                                                   m_foregroundColor.blueF(), 0.022));
            }
            drawMarkdownLine(painter, line, y, activeBlocks);
        } else {
            if (line == caretLine && selStart == selEnd) {
                const QRectF activeRect = preview
                        ? QRectF(fieldLeft, y, fieldWidth, rowHeight)
                        : QRectF(gutter, y, width() - gutter, rowHeight);
                painter->fillRect(activeRect, m_currentLineColor);
            }
            drawLine(painter, line, selStart, selEnd);
        }
    }

    QPointF caret = cursorPoint();
    const qreal caretRowHeight = m_lineHeight;
    if (!m_preedit.isEmpty()) {
        painter->setFont(m_font);
        const qreal baseline = caret.y() + (caretRowHeight - metrics.height()) / 2.0 + metrics.ascent();
        painter->setPen(m_caretColor);
        painter->drawText(QPointF(caret.x(), baseline), m_preedit);
        const qreal preeditWidth = metrics.horizontalAdvance(m_preedit);
        painter->fillRect(QRectF(caret.x(), caret.y() + caretRowHeight - 3.0, preeditWidth, 2.0), m_caretColor);
        caret.setX(caret.x() + preeditWidth);
    }

    painter->restore();

    if (gutter > 0.0) {
        painter->save();
        painter->setFont(m_font);
        const qreal numberRight = textLeft() - 14.0;
        painter->setClipRect(QRectF(0.0, 0.0, numberRight + 2.0, height()));
        const qreal right = numberRight;
        for (int line = firstLine; line <= lastLine; ++line) {
            const qreal actualHeight = lineHeightAt(line);
            if (actualHeight <= 0.0)
                continue;
            const qreal rowHeight = qMax(m_lineHeight, actualHeight);
            const qreal y = lineY(line);
            if (y + rowHeight < 0.0 || y > height())
                continue;
            if (preview && lineRenderedNow(line, activeBlocks)) {
                const MarkdownLine &ml = m_markdownPreview->line(line);
                if (ml.blockIndex >= 0
                    && m_markdownPreview->block(ml.blockIndex).kind == MarkdownBlockKind::Frontmatter) {
                    continue;
                }
            }
            qreal numberRowHeight = m_lineHeight;
            if (preview && lineRenderedNow(line, activeBlocks)) {
                const MarkdownLine &ml = m_markdownPreview->line(line);
                if (ml.blockIndex >= 0) {
                    const MarkdownBlock &mb = m_markdownPreview->block(ml.blockIndex);
                    numberRowHeight = markdownBaseRowHeight(line, ml, mb);
                }
            }
            if (numberRowHeight <= 0.0)
                numberRowHeight = rowHeight;
            const QString number = QString::number(line + 1);
            const qreal baseline = y + (numberRowHeight - metrics.height()) / 2.0 + metrics.ascent();
            const qreal numberWidth = metrics.horizontalAdvance(number);
            painter->setOpacity(line == caretLine ? 1.0 : 0.6);
            painter->setPen(line == caretLine ? m_foregroundColor : m_lineNumberColor);
            painter->drawText(QPointF(right - numberWidth, baseline), number);
        }
        painter->restore();
    }
}
