#include "editoritem.h"
#include "highlighter.h"
#include "lexer.h"
#include "searchcontroller.h"
#include "textdocument.h"

#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QUrl>
#include <QVariantMap>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
constexpr int TabWidth = 4;
constexpr qreal TableCellPadding = 10.0;
}

EditorItem::EditorItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setFlag(ItemAcceptsInputMethod, true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::IBeamCursor);
    setOpaquePainting(true);
    setAntialiasing(true);

    m_highlighter = new Highlighter(this);
    connect(m_highlighter, &Highlighter::updated, this, [this] { update(); });

    m_markdownPreview = new MarkdownPreview(this);
    connect(m_markdownPreview, &MarkdownPreview::changed, this, [this] {
        invalidateLineLayout();
        update();
    });

    m_blinkTimer.setInterval(530);
    connect(&m_blinkTimer, &QTimer::timeout, this, [this] {
        m_caretVisible = !m_caretVisible;
        update();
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
    if (m_highlighter)
        m_highlighter->setDocument(document);
    if (m_markdownPreview)
        m_markdownPreview->setDocument(document);
    updateMarkdownPreviewState();
    if (m_document) {
        connect(m_document, &TextDocument::contentChanged, this, &EditorItem::onContentChanged);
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
    invalidateLineLayout();
    clampScroll();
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
    emit lineNumbersVisibleChanged();
    update();
}

bool EditorItem::previewActive() const
{
    return m_previewEnabled && m_languageId == LanguageId::Markdown && m_document
           && !m_document->isLargeFileMode();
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
    const int digits = qMax(3, QString::number(m_document->lineCount()).size());
    const QFontMetricsF metrics(m_font);
    return digits * metrics.averageCharWidth() + 28.0;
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
    if (line.headingLevel > 0) {
        const QFont font = markdownFont(MarkdownRun(), line.headingLevel, false);
        const QFontMetricsF metrics(font);
        return qMax<qreal>(m_lineHeight, std::ceil(metrics.height() * 1.35));
    }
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
    const qreal base = markdownBaseRowHeight(lineIndex, line, block);
    if (base <= 0.0 || !markdownBlockWraps(block))
        return base;
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
    const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, startX, available, false);
    return base * qMax(1, rows.size());
}

QVector<qreal> EditorItem::markdownTableColumnWidths(const MarkdownBlock &block) const
{
    if (!m_markdownPreview)
        return {};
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
    return widths;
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
                cellLine, textLeft() - m_xOffset + TableCellPadding, inner, line.tableHeader);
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
    m_lineHeights.resize(count);
    m_lineTops.resize(count + 1);
    if (count <= 0) {
        m_lineTops[0] = 0.0;
        return;
    }
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_markdownPreview->lineCount() == count;
    QSet<int> active;
    if (preview)
        active = activeMarkdownBlocks();
    qreal y = 0.0;
    for (int line = 0; line < count; ++line) {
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
    emit scrollChanged();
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
}

void EditorItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    invalidateLineLayout();
    clampScroll();
    emit layoutChanged();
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
    invalidateLineLayout();
    emit completionDismissed();
    clampScroll();
    emit scrollChanged();
    emit layoutChanged();
    emit cursorChanged();
    if (m_search)
        m_search->setCursorOffset(0);
    update();
}

void EditorItem::onDocumentReset()
{
    resetView();
}

void EditorItem::onMetadataChanged()
{
    updateMarkdownPreviewState();
    update();
}

void EditorItem::onContentChanged()
{
    if (!m_document)
        return;
    const qint64 length = m_document->length();
    m_cursor = qBound<qint64>(0, m_cursor, length);
    m_anchor = qBound<qint64>(0, m_anchor, length);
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
    invalidateLineLayout();
    if (m_search)
        m_search->setCursorOffset(m_cursor);
    emit cursorChanged();
    updateCompletion();
}

void EditorItem::restartBlink()
{
    m_caretVisible = true;
    if (hasActiveFocus())
        m_blinkTimer.start();
    else
        m_blinkTimer.stop();
    update();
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
                             QRectF(cursorPoint(), QSizeF(2.0, lineHeightAt(line))));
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
    if (!line.contains(QLatin1Char('\t')))
        return line;
    QString display;
    display.reserve(line.size() + 8);
    for (const QChar c : line) {
        if (c == QLatin1Char('\t'))
            display.append(QStringLiteral("    "));
        else
            display.append(c);
    }
    return display;
}

qsizetype EditorItem::displayColumn(const QString &line, qint64 column)
{
    column = qBound<qint64>(0, column, line.size());
    qsizetype display = static_cast<qsizetype>(column);
    for (qint64 i = 0; i < column; ++i) {
        if (line.at(static_cast<qsizetype>(i)) == QLatin1Char('\t'))
            display += TabWidth - 1;
    }
    return display;
}

qreal EditorItem::columnX(const QString &line, qint64 column) const
{
    const QString display = displayLine(line);
    const qsizetype displayCol = displayColumn(line, column);
    const QFontMetricsF metrics(m_font);
    return metrics.horizontalAdvance(display.left(displayCol));
}

bool EditorItem::rawLineWraps() const
{
    return previewActive();
}

int EditorItem::sourceColumnForDisplayColumn(const QString &line, int displayCol) const
{
    displayCol = qMax(0, displayCol);
    for (int col = 0; col <= line.size(); ++col) {
        if (displayColumn(line, col) >= displayCol)
            return col;
    }
    return line.size();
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
        prefix[i + 1] = prefix[i] + metrics.horizontalAdvance(display.mid(i, 1));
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
    const QString display = displayLine(m_document->lineText(lineIndex));
    const qreal available = qMax<qreal>(40.0, width() - rightPadding() - textLeft());
    return wrapDisplayRows(display, available);
}

QPointF EditorItem::cursorPoint() const
{
    if (!m_document)
        return QPointF(leftPadding(), topPadding());
    const int line = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    if (rawLineWraps()) {
        const QString display = displayLine(lineText);
        const int displayCol = static_cast<int>(displayColumn(lineText, m_cursor - lineStart));
        const QVector<QPair<int, int>> rows = wrapDisplayRows(
                display, qMax<qreal>(40.0, width() - rightPadding() - textLeft()));
        int row = rows.size() - 1;
        for (int r = 0; r < rows.size(); ++r) {
            if (displayCol <= rows.at(r).second) {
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

    invalidateLineLayout();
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
        const QVector<QPair<int, int>> rows = wrapDisplayRows(
                display, qMax<qreal>(40.0, width() - rightPadding() - textLeft()));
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
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        replaceSelection(clipboard->text());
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
            copySelection();
            event->accept();
            return;
        }
        break;
    case Qt::Key_X:
        if (ctrl) {
            cutSelection();
            event->accept();
            return;
        }
        break;
    case Qt::Key_V:
        if (ctrl) {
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
        if (selectionStart() != selectionEnd()) {
            deleteSelection();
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
        if (selectionStart() != selectionEnd()) {
            deleteSelection();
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
        invalidateLineLayout();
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
        m_dragging = false;
        event->accept();
        return;
    }
    event->ignore();
}

void EditorItem::hoverMoveEvent(QHoverEvent *event)
{
    setCursor(markdownInteractiveAt(event->position()) ? Qt::PointingHandCursor : Qt::IBeamCursor);
    event->accept();
}

void EditorItem::hoverLeaveEvent(QHoverEvent *event)
{
    setCursor(Qt::IBeamCursor);
    event->accept();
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
    m_caretVisible = false;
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
        const int line = m_document ? m_document->lineForOffset(m_cursor) : 0;
        const qreal preeditWidth = m_preedit.isEmpty()
                                       ? 0.0
                                       : QFontMetricsF(m_font).horizontalAdvance(m_preedit);
        return QRectF(point.x() + preeditWidth, point.y(), 2.0, qMax(m_lineHeight, lineHeightAt(line)));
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
            ? wrapDisplayRows(display, qMax<qreal>(40.0, width() - rightPadding() - textLeft()))
            : QVector<QPair<int, int>>{qMakePair(0, display.size())};
    QVector<qreal> prefix(display.size() + 1, 0.0);
    for (int i = 0; i < display.size(); ++i)
        prefix[i + 1] = prefix[i] + metrics.horizontalAdvance(display.mid(i, 1));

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
    if (block.alwaysRaw || activeBlocks.contains(bi))
        return false;
    return true;
}

QSet<int> EditorItem::activeMarkdownBlocks() const
{
    QSet<int> active;
    if (!m_document || !m_markdownPreview)
        return active;
    const int cursorLine = m_document->lineForOffset(m_cursor);
    const qint64 start = selectionStart();
    const qint64 end = selectionEnd();
    const int minLine = m_document->lineForOffset(start);
    const int maxLine = m_document->lineForOffset(end);
    return m_markdownPreview->activeBlocks(cursorLine, minLine, maxLine, end > start);
}

qreal EditorItem::markdownCharWidth() const
{
    return QFontMetricsF(m_font).averageCharWidth();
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

QVector<EditorItem::MarkdownRunLayout> EditorItem::layoutMarkdownRuns(
    const MarkdownLine &line, qreal startX, bool forceBold) const
{
    QVector<MarkdownRunLayout> layouts;
    layouts.reserve(line.runs.size());
    qreal total = 0.0;
    for (int i = 0; i < line.runs.size(); ++i) {
        const MarkdownRun &run = line.runs.at(i);
        MarkdownRunLayout item;
        item.runIndex = i;
        item.font = markdownFont(run, line.headingLevel, forceBold);
        item.sourceStart = run.sourceStart;
        item.sourceEnd = run.sourceEnd;
        if (run.style & MdStyleEmbed) {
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
    const MarkdownLine &line, qreal startX, qreal availableWidth, bool forceBold) const
{
    QVector<MarkdownRowLayout> rows;
    rows.append(MarkdownRowLayout());
    const qreal maxWidth = qMax<qreal>(40.0, availableWidth);

    auto appendItem = [&](MarkdownRunLayout item) {
        item.x = rows.last().width;
        rows.last().width += item.width;
        rows.last().layouts.append(item);
    };

    for (int i = 0; i < line.runs.size(); ++i) {
        const MarkdownRun &run = line.runs.at(i);
        const QFont font = markdownFont(run, line.headingLevel, forceBold);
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

    int rowOrdinal = 0;
    for (int row = qMax(0, block.startLine); row < lineIndex; ++row) {
        const MarkdownLine &other = m_markdownPreview->line(row);
        if (!other.tableSeparator && other.blockIndex == line.blockIndex)
            ++rowOrdinal;
    }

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
            cellRows[c] = layoutMarkdownRows(cellLine, colX + TableCellPadding, inner,
                                             line.tableHeader);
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
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, startX, available, false);
        for (int r = 0; r < rows.size(); ++r) {
            paintMarkdownRuns(painter, lineIndex, line, line.runs, rows.at(r).layouts,
                              y + r * rowHeight, rowHeight, false);
        }
    } else {
        const auto layouts = layoutMarkdownRuns(line, startX, false);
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
        const QVector<qreal> widths = markdownTableColumnWidths(block);
        if (!widths.isEmpty()) {
            int col = 0;
            qreal colX = textLeft() - m_xOffset;
            while (col + 1 < widths.size() && point.x() > colX + widths.at(col)) {
                colX += widths.at(col);
                ++col;
            }
            const QVector<MarkdownRun> cellRuns = line.tableCells.value(col);
            if (!cellRuns.isEmpty()) {
                MarkdownLine cellLine;
                cellLine.runs = cellRuns;
                cellLine.align = block.tableAligns.value(col, 0);
                const qreal inner = qMax<qreal>(20.0, widths.value(col) - 2.0 * TableCellPadding);
                const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(
                        cellLine, colX + TableCellPadding, inner, line.tableHeader);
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
        const int col = qBound(0, static_cast<int>(std::lround((point.x() - (textLeft() - m_xOffset)) / charW)),
                               rawLine.size());
        return lineStart + col;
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
        if (point.x() < layout.x || point.x() > layout.x + layout.width)
            return -1;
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
    };
    if (markdownBlockWraps(block)) {
        const qreal rowHeight = markdownBaseRowHeight(lineIndex, line, block);
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, startX, available, false);
        if (!rows.isEmpty()) {
            const int rowIndex = qBound(0,
                    static_cast<int>(std::floor((point.y() - lineY(lineIndex))
                                                / qMax<qreal>(1.0, rowHeight))),
                    rows.size() - 1);
            for (const MarkdownRunLayout &layout : rows.at(rowIndex).layouts) {
                const qint64 resolved = resolveLayout(layout, line.runs);
                if (resolved >= 0)
                    return resolved;
            }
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
    const auto layouts = layoutMarkdownRuns(line, startX, false);
    for (const MarkdownRunLayout &layout : layouts) {
        const qint64 resolved = resolveLayout(layout, line.runs);
        if (resolved >= 0)
            return resolved;
    }
    const MarkdownRun &lastRun = line.runs.last();
    int sourceColumn = lastRun.sourceEnd >= 0 ? lastRun.sourceEnd : rawLine.size();
    return lineStart + qBound(0, sourceColumn, rawLine.size());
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
                cellLine, colX + TableCellPadding, inner, line.tableHeader);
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
        const qreal baseHeight = markdownBaseRowHeight(lineIndex, line, block);
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, startX, available, false);
        if (!rows.isEmpty()) {
            const int rowIndex = qBound(0,
                    static_cast<int>(std::floor((point.y() - rowTop) / qMax<qreal>(1.0, baseHeight))),
                    rows.size() - 1);
            layouts = rows.at(rowIndex).layouts;
        }
    } else {
        layouts = layoutMarkdownRuns(line, startX, false);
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
                        cellLine, colX + TableCellPadding, inner, line.tableHeader);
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
        const qreal baseHeight = markdownBaseRowHeight(lineIndex, line, block);
        const qreal available = qMax<qreal>(40.0, width() - rightPadding() - startX);
        const QVector<MarkdownRowLayout> rows = layoutMarkdownRows(line, startX, available, false);
        if (!rows.isEmpty()) {
            const qreal rowTop = lineY(lineIndex);
            const int rowIndex = qBound(0,
                    static_cast<int>(std::floor((point.y() - rowTop) / qMax<qreal>(1.0, baseHeight))),
                    rows.size() - 1);
            return openRunAt(line.runs, rows.at(rowIndex).layouts);
        }
        return false;
    }
    const auto layouts = layoutMarkdownRuns(line, startX, false);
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
    const qreal caretRowHeight = qMax(m_lineHeight, lineHeightAt(caretLine));
    if (!m_preedit.isEmpty()) {
        painter->setFont(m_font);
        const qreal baseline = caret.y() + (caretRowHeight - metrics.height()) / 2.0 + metrics.ascent();
        painter->setPen(m_caretColor);
        painter->drawText(QPointF(caret.x(), baseline), m_preedit);
        const qreal preeditWidth = metrics.horizontalAdvance(m_preedit);
        painter->fillRect(QRectF(caret.x(), caret.y() + caretRowHeight - 3.0, preeditWidth, 2.0), m_caretColor);
        caret.setX(caret.x() + preeditWidth);
    }

    const bool renderedCaret = preview && lineRenderedNow(caretLine, activeBlocks);
    if (hasActiveFocus() && m_caretVisible && !renderedCaret) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(m_caretColor);
        painter->drawRoundedRect(QRectF(caret.x(), caret.y() + 2.0, 2.0,
                                        qMax<qreal>(2.0, caretRowHeight - 4.0)),
                                 1.0, 1.0);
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
