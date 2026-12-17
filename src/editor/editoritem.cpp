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
}

EditorItem::EditorItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setFlag(ItemAcceptsInputMethod, true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setCursor(Qt::IBeamCursor);
    setOpaquePainting(true);
    setAntialiasing(true);

    m_highlighter = new Highlighter(this);
    connect(m_highlighter, &Highlighter::updated, this, [this] { update(); });

    m_markdownPreview = new MarkdownPreview(this);
    connect(m_markdownPreview, &MarkdownPreview::changed, this, [this] { update(); });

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
    emit previewEnabledChanged();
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
}

qreal EditorItem::gutterWidth() const
{
    if (!m_document)
        return 0.0;
    const int digits = qMax(3, QString::number(m_document->lineCount()).size());
    const QFontMetricsF metrics(m_font);
    return digits * metrics.averageCharWidth() + 28.0;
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

qreal EditorItem::contentHeight() const
{
    if (!m_document)
        return topPadding() * 2.0;
    return topPadding() * 2.0 + static_cast<qreal>(m_document->lineCount()) * m_lineHeight;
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
    clampScroll();
    ensureCursorVisible();
    updateCursorMetrics();
    emit layoutChanged();
    update();
}

void EditorItem::updateCursorMetrics()
{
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
    m_document->edit(start, end - start, text);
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

QPointF EditorItem::cursorPoint() const
{
    if (!m_document)
        return QPointF(leftPadding(), topPadding());
    const int line = m_document->lineForOffset(m_cursor);
    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    const qreal x = textLeft() + columnX(lineText, m_cursor - lineStart) - m_xOffset;
    const qreal y = topPadding() + static_cast<qreal>(line) * m_lineHeight - m_scrollY;
    return QPointF(x, y);
}

void EditorItem::ensureCursorVisible()
{
    if (!m_document)
        return;

    const int line = m_document->lineForOffset(m_cursor);
    const qreal lineTop = topPadding() + static_cast<qreal>(line) * m_lineHeight;
    const qreal viewHeight = height();
    if (lineTop < m_scrollY + topPadding()) {
        setScrollY(lineTop - topPadding());
    } else if (lineTop + m_lineHeight > m_scrollY + viewHeight) {
        setScrollY(lineTop + m_lineHeight - viewHeight + 2.0);
    }

    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    const qreal x = columnX(lineText, m_cursor - lineStart);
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
    const int line = qBound(0, static_cast<int>(std::floor(contentY / m_lineHeight)),
                            m_document->lineCount() - 1);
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

    m_document->edit(start, end - start, normalized);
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
    m_document->edit(start, end - start, QString());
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
            if (shift)
                m_document->redo();
            else
                m_document->undo();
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
            m_document->redo();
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
            m_document->edit(previous, m_cursor - previous, QString());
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
            m_document->edit(m_cursor, next - m_cursor, QString());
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
            clickLine = qBound(0, static_cast<int>(std::floor(contentY / m_lineHeight)),
                               m_document->lineCount() - 1);
            previewRendered = lineRenderedNow(clickLine, activeMarkdownBlocks());
        }
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        if (previewRendered && tryOpenMarkdownLink(clickLine, event->position())) {
            event->accept();
            return;
        }
        if (!previewRendered && tryOpenRawNoteLink(clickLine, event->position())) {
            event->accept();
            return;
        }
    }
    if (previewRendered && tryToggleMarkdownTask(clickLine, event->position())) {
        event->accept();
        return;
    }
    const qint64 pos = positionAt(event->position());
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        setCaret(pos, true);
    } else {
        m_anchor = pos;
        m_cursor = pos;
        m_preedit.clear();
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

void EditorItem::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (!m_document || event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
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

    const QString lineText = m_document->lineText(line);
    const QString display = displayLine(lineText);
    const qint64 lineStart = m_document->lineStart(line);
    const qint64 lineEnd = m_document->lineEnd(line);
    const qint64 nextStart = line + 1 < m_document->lineCount() ? m_document->lineStart(line + 1)
                                                                 : m_document->length();
    const QFontMetricsF metrics(m_font);
    const qreal x0 = textLeft() - m_xOffset;
    const qreal y = topPadding() + static_cast<qreal>(line) * m_lineHeight - m_scrollY;
    const qreal baseline = y + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();

    if (m_search && m_search->active()) {
        const QVector<LiteralSearchScanner::Match> matches = m_search->matchesForLine(line);
        for (const LiteralSearchScanner::Match &match : matches) {
            const qint64 from = qMax(match.start, lineStart);
            const qint64 to = qMin(match.start + match.length, lineEnd);
            if (to <= from)
                continue;
            const qint64 fromCol = qBound<qint64>(0, from - lineStart, lineText.size());
            const qint64 toCol = qBound<qint64>(fromCol, to - lineStart, lineText.size());
            const qreal left = x0 + columnX(lineText, fromCol);
            const qreal right = x0 + columnX(lineText, toCol);
            const bool current = m_search->hasCurrentMatch()
                                 && m_search->currentStart() == match.start
                                 && m_search->currentLength() == match.length;
            painter->fillRect(QRectF(left, y + 2.0, qMax<qreal>(2.0, right - left),
                                     m_lineHeight - 4.0),
                              current ? m_currentMatchColor : m_matchColor);
        }
    }

    if (selEnd > selStart && selEnd > lineStart && selStart < nextStart) {
        const qint64 from = qMax(selStart, lineStart);
        const qint64 to = qMin(selEnd, nextStart);
        const qint64 fromCol = qBound<qint64>(0, from - lineStart, lineText.size());
        const qint64 toCol = qBound<qint64>(0, qMin(to, lineEnd) - lineStart, lineText.size());
        const qreal left = x0 + columnX(lineText, fromCol);
        qreal right = x0 + columnX(lineText, toCol);
        if (to > lineEnd)
            right = qMax(right, left + metrics.horizontalAdvance(QStringLiteral(" ")));
        if (right - left > 0.0 || to > lineEnd) {
            painter->fillRect(QRectF(left, y + 2.0, qMax<qreal>(2.0, right - left), m_lineHeight - 4.0),
                              m_selectionColor);
        }
    }

    QVector<Token> tokens;
    if (m_highlighter)
        tokens = m_highlighter->tokensForLine(line);

    if (tokens.isEmpty()) {
        painter->setPen(m_foregroundColor);
        painter->drawText(QPointF(x0, baseline), display);
        return;
    }

    const auto drawSegment = [&](int sourceStart, int sourceEnd, const QColor &color) {
        sourceStart = qBound(0, sourceStart, lineText.size());
        sourceEnd = qBound(sourceStart, sourceEnd, lineText.size());
        if (sourceEnd <= sourceStart)
            return;
        const qsizetype displayStart = displayColumn(lineText, sourceStart);
        const qsizetype displayEnd = displayColumn(lineText, sourceEnd);
        if (displayEnd <= displayStart)
            return;
        const qreal x = x0 + metrics.horizontalAdvance(display.left(displayStart));
        painter->setPen(color);
        painter->drawText(QPointF(x, baseline), display.mid(displayStart, displayEnd - displayStart));
    };

    int sourcePos = 0;
    for (const Token &token : tokens) {
        const int tokenStart = qBound(0, token.start, lineText.size());
        const int tokenEnd = qBound(tokenStart, token.start + token.length, lineText.size());
        if (tokenStart > sourcePos)
            drawSegment(sourcePos, tokenStart, m_foregroundColor);
        if (tokenEnd > tokenStart)
            drawSegment(tokenStart, tokenEnd, colorForToken(static_cast<int>(token.kind)));
        sourcePos = qMax(sourcePos, tokenEnd);
    }
    if (sourcePos < lineText.size())
        drawSegment(sourcePos, lineText.size(), m_foregroundColor);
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
        scale = 1.45;
    else if (headingLevel == 2)
        scale = 1.3;
    else if (headingLevel == 3)
        scale = 1.15;
    else if (headingLevel == 4)
        scale = 1.05;
    if (run.style & (MdStyleSub | MdStyleSup))
        scale *= 0.75;
    if (scale != 1.0)
        font.setPixelSize(qBound(8, static_cast<int>(qRound(m_fontPixelSize * scale)), 48));
    font.setBold(forceBold || (run.style & MdStyleBold) || headingLevel > 0);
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
        if (headingLevel > 0)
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

void EditorItem::paintMarkdownRuns(QPainter *painter, int lineIndex, const MarkdownLine &line,
                                   const QVector<MarkdownRun> &runs,
                                   const QVector<MarkdownRunLayout> &layouts,
                                   qreal y, bool forceBold) const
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
            painter->fillRect(QRectF(layout.x, y + 2.0, layout.width, m_lineHeight - 4.0),
                              QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.10));
            painter->save();
            painter->setPen(QPen(accent, 1.3));
            painter->setBrush(Qt::NoBrush);
            const QRectF page(layout.x + 5.0, y + (m_lineHeight - 11.0) / 2.0, 9.0, 11.0);
            painter->drawRoundedRect(page, 1.0, 1.0);
            painter->drawLine(QPointF(page.left() + 2.5, page.top() + 4.5),
                              QPointF(page.right() - 2.5, page.top() + 4.5));
            painter->drawLine(QPointF(page.left() + 2.5, page.top() + 7.0),
                              QPointF(page.right() - 2.5, page.top() + 7.0));
            painter->restore();
            const QFontMetricsF metrics(layout.font);
            const qreal baseline = y + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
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
            painter->fillRect(QRectF(layout.x - 1.0, y + 1.0, layout.width + 2.0, m_lineHeight - 2.0),
                              run.background);
        } else if (run.style & MdStyleCode) {
            painter->fillRect(QRectF(layout.x - 1.0, y + 2.0, layout.width + 2.0, m_lineHeight - 4.0),
                              QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                               m_foregroundColor.blueF(), 0.08));
        } else if (run.style & MdStyleMark) {
            const QColor accent = paletteRole(QStringLiteral("accent"), m_caretColor);
            painter->fillRect(QRectF(layout.x - 1.0, y + 2.0, layout.width + 2.0, m_lineHeight - 4.0),
                              QColor::fromRgbF(accent.redF(), accent.greenF(), accent.blueF(), 0.25));
        }
        if (!matches.isEmpty() && run.sourceStart >= 0) {
            const QFontMetricsF metrics(layout.font);
            for (const LiteralSearchScanner::Match &match : matches) {
                const qint64 matchStart = match.start;
                const qint64 matchEnd = match.start + match.length;
                const qint64 overlapStart = qMax<qint64>(matchStart, run.sourceStart);
                const qint64 overlapEnd = qMin<qint64>(matchEnd, run.sourceEnd);
                if (overlapEnd <= overlapStart)
                    continue;
                const int localStart = qBound(0, static_cast<int>(overlapStart - run.sourceStart), run.text.size());
                const int localEnd = qBound(localStart, static_cast<int>(overlapEnd - run.sourceStart), run.text.size());
                if (localEnd <= localStart)
                    continue;
                const qreal left = layout.x + metrics.horizontalAdvance(run.text.left(localStart));
                const qreal right = layout.x + metrics.horizontalAdvance(run.text.left(localEnd));
                const bool current = m_search->hasCurrentMatch()
                                     && m_search->currentStart() == match.start
                                     && m_search->currentLength() == match.length;
                painter->fillRect(QRectF(left, y + 2.0, qMax<qreal>(2.0, right - left), m_lineHeight - 4.0),
                                  current ? m_currentMatchColor : m_matchColor);
            }
        }
        const QFontMetricsF metrics(layout.font);
        qreal baseline = y + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
        if (run.style & MdStyleSub)
            baseline += 3.0;
        else if (run.style & MdStyleSup)
            baseline -= 3.0;
        painter->setFont(layout.font);
        painter->setPen(color);
        painter->drawText(QPointF(layout.x, baseline), layout.text);
    }
}

void EditorItem::drawCheckbox(QPainter *painter, qreal x, qreal y, bool checked) const
{
    const qreal size = 12.0;
    const qreal top = y + (m_lineHeight - size) / 2.0;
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
    const qreal charW = markdownCharWidth();
    const qreal startX = textLeft() - m_xOffset;
    const int cols = qMax(block.tableWidths.size(), line.tableCells.size());
    if (cols <= 0)
        return;
    QVector<int> widths(cols, 0);
    int total = 0;
    for (int c = 0; c < cols; ++c) {
        widths[c] = qMax(1, block.tableWidths.value(c, 0)) + 2;
        total += widths[c];
    }
    const qreal totalWidth = total * charW;
    if (line.tableSeparator) {
        painter->fillRect(QRectF(startX, y + m_lineHeight / 2.0, totalWidth, 1.0),
                          QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.18));
        return;
    }
    qreal colX = startX;
    for (int c = 0; c < cols; ++c) {
        const qreal colWidth = widths.at(c) * charW;
        painter->fillRect(QRectF(colX, y, 1.0, m_lineHeight),
                          QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.12));
        if (c == cols - 1) {
            painter->fillRect(QRectF(colX + colWidth - 1.0, y, 1.0, m_lineHeight),
                              QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                               m_foregroundColor.blueF(), 0.12));
        }
        const QVector<MarkdownRun> cellRuns = line.tableCells.value(c);
        if (!cellRuns.isEmpty()) {
            MarkdownLine cellLine;
            cellLine.runs = cellRuns;
            qreal contentWidth = 0.0;
            for (const MarkdownRun &run : cellRuns) {
                const QFont font = markdownFont(run, 0, line.tableHeader);
                contentWidth += QFontMetricsF(font).horizontalAdvance(run.text);
            }
            const qreal inner = (widths.at(c) - 2) * charW;
            qreal contentX = colX + charW;
            const int align = block.tableAligns.value(c, 0);
            if (align == 1)
                contentX += qMax<qreal>(0.0, (inner - contentWidth) / 2.0);
            else if (align == 2)
                contentX += qMax<qreal>(0.0, inner - contentWidth);
            const auto layouts = layoutMarkdownRuns(cellLine, contentX, line.tableHeader);
            paintMarkdownRuns(painter, lineIndex, cellLine, cellRuns, layouts, y, line.tableHeader);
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
    if (line.horizontalRule || block.kind == MarkdownBlockKind::ThematicBreak) {
        painter->fillRect(QRectF(textLeft() - m_xOffset, y + m_lineHeight / 2.0,
                                 qMax<qreal>(0.0, width() - textLeft() - rightPadding() + m_xOffset), 1.0),
                          QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                           m_foregroundColor.blueF(), 0.2));
        return;
    }
    if (block.kind == MarkdownBlockKind::Table) {
        drawMarkdownTable(painter, lineIndex, line, block, y);
        return;
    }
    if (block.kind == MarkdownBlockKind::Frontmatter
        && (lineIndex == block.startLine || lineIndex == block.endLine))
        return;
    const qreal charW = markdownCharWidth();
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task) {
        drawCheckbox(painter, startX, y, line.taskChecked);
        startX += 3.0 * charW;
    }
    const auto layouts = layoutMarkdownRuns(line, startX, false);
    paintMarkdownRuns(painter, lineIndex, line, line.runs, layouts, y, false);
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
    if (block.kind == MarkdownBlockKind::Table || line.horizontalRule || line.tableSeparator) {
        const int col = qBound(0, static_cast<int>(std::lround((point.x() - (textLeft() - m_xOffset)) / charW)),
                               rawLine.size());
        return lineStart + col;
    }
    if (line.runs.isEmpty())
        return lineStart;
    qreal startX = textLeft() - m_xOffset + line.indentChars * charW;
    if (line.task)
        startX += 3.0 * charW;
    const auto layouts = layoutMarkdownRuns(line, startX, false);
    for (int i = 0; i < layouts.size(); ++i) {
        const MarkdownRunLayout &layout = layouts.at(i);
        const MarkdownRun &run = line.runs.at(layout.runIndex);
        if (point.x() >= layout.x && point.x() <= layout.x + layout.width) {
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
            int sourceColumn = run.sourceStart >= 0 ? run.sourceStart + best : 0;
            return lineStart + qBound(0, sourceColumn, rawLine.size());
        }
    }
    const MarkdownRun &lastRun = line.runs.last();
    int sourceColumn = lastRun.sourceEnd >= 0 ? lastRun.sourceEnd : rawLine.size();
    return lineStart + qBound(0, sourceColumn, rawLine.size());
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
        const int cols = qMax(block.tableWidths.size(), line.tableCells.size());
        if (cols <= 0)
            return false;
        const qreal startX = textLeft() - m_xOffset;
        qreal colX = startX;
        for (int c = 0; c < cols; ++c) {
            const int widthChars = qMax(1, block.tableWidths.value(c, 0)) + 2;
            const qreal colWidth = widthChars * charW;
            const QVector<MarkdownRun> cellRuns = line.tableCells.value(c);
            if (!cellRuns.isEmpty()) {
                MarkdownLine cellLine;
                cellLine.runs = cellRuns;
                qreal contentWidth = 0.0;
                for (const MarkdownRun &run : cellRuns)
                    contentWidth += QFontMetricsF(markdownFont(run, 0, line.tableHeader))
                                        .horizontalAdvance(run.text);
                const qreal inner = (widthChars - 2) * charW;
                qreal contentX = colX + charW;
                const int align = block.tableAligns.value(c, 0);
                if (align == 1)
                    contentX += qMax<qreal>(0.0, (inner - contentWidth) / 2.0);
                else if (align == 2)
                    contentX += qMax<qreal>(0.0, inner - contentWidth);
                const auto layouts = layoutMarkdownRuns(cellLine, contentX, line.tableHeader);
                if (openRunAt(cellRuns, layouts))
                    return true;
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
    const qreal rowTop = topPadding() + lineIndex * m_lineHeight - m_scrollY;
    if (point.y() < rowTop || point.y() > rowTop + m_lineHeight)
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
    if (m_document->slice(offset, 1) != replacement)
        m_document->edit(offset, 1, replacement);
    return true;
}

void EditorItem::paint(QPainter *painter)
{
    painter->fillRect(boundingRect(), m_backgroundColor);
    if (!m_document)
        return;

    painter->setFont(m_font);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    const int firstLine = qMax(0, static_cast<int>(std::floor(m_scrollY / m_lineHeight)) - 1);
    const int lastLine = qMin(m_document->lineCount() - 1,
                              static_cast<int>(std::ceil((m_scrollY + height()) / m_lineHeight)) + 1);
    if (m_highlighter && lastLine >= firstLine)
        m_highlighter->requestLines(firstLine, lastLine);
    if (previewActive() && m_markdownPreview)
        m_markdownPreview->ensureParsed();
    const bool preview = previewActive() && m_markdownPreview && m_markdownPreview->hasData()
                         && m_markdownPreview->lineCount() == m_document->lineCount();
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
    for (int line = firstLine; line <= lastLine; ++line) {
        const qreal y = topPadding() + static_cast<qreal>(line) * m_lineHeight - m_scrollY;
        if (y + m_lineHeight < 0.0 || y > height())
            continue;
        const bool rendered = preview && lineRenderedNow(line, activeBlocks);
        if (rendered) {
            const MarkdownLine &ml = m_markdownPreview->line(line);
            const MarkdownBlock &mb = m_markdownPreview->block(ml.blockIndex);
            if (mb.kind == MarkdownBlockKind::Callout) {
                const QColor color = previewRoleColor(mb.calloutColor);
                painter->fillRect(QRectF(gutter, y, width() - gutter, m_lineHeight),
                                  QColor::fromRgbF(color.redF(), color.greenF(), color.blueF(), 0.12));
                painter->fillRect(QRectF(textLeft(), y + 1.0, 2.0, m_lineHeight - 2.0), color);
            } else if (mb.kind == MarkdownBlockKind::BlockQuote) {
                painter->fillRect(QRectF(textLeft(), y + 1.0, 2.0, m_lineHeight - 2.0),
                                  QColor::fromRgbF(m_foregroundColor.redF(), m_foregroundColor.greenF(),
                                                   m_foregroundColor.blueF(), 0.25));
            } else if (mb.kind == MarkdownBlockKind::CodeBlock) {
                const QRectF codeRect(gutter + 4.0, y, qMax<qreal>(0.0, width() - gutter - 20.0),
                                      m_lineHeight);
                painter->fillRect(codeRect, QColor::fromRgbF(m_foregroundColor.redF(),
                                                             m_foregroundColor.greenF(),
                                                             m_foregroundColor.blueF(), 0.05));
            }
            drawMarkdownLine(painter, line, y, activeBlocks);
        } else {
            if (line == caretLine && selStart == selEnd)
                painter->fillRect(QRectF(gutter, y, width() - gutter, m_lineHeight), m_currentLineColor);
            drawLine(painter, line, selStart, selEnd);
        }
    }

    QPointF caret = cursorPoint();
    if (!m_preedit.isEmpty()) {
        const qreal baseline = caret.y() + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
        painter->setPen(m_caretColor);
        painter->drawText(QPointF(caret.x(), baseline), m_preedit);
        const qreal preeditWidth = metrics.horizontalAdvance(m_preedit);
        painter->fillRect(QRectF(caret.x(), caret.y() + m_lineHeight - 3.0, preeditWidth, 2.0), m_caretColor);
        caret.setX(caret.x() + preeditWidth);
    }

    if (hasActiveFocus() && m_caretVisible)
        painter->fillRect(QRectF(caret.x(), caret.y() + 3.0, 2.0, m_lineHeight - 6.0), m_caretColor);
    painter->restore();

    if (gutter > 0.0) {
        painter->save();
        painter->setClipRect(QRectF(0.0, 0.0, gutter, height()));
        const qreal right = gutter - 14.0;
        for (int line = firstLine; line <= lastLine; ++line) {
            const qreal y = topPadding() + static_cast<qreal>(line) * m_lineHeight - m_scrollY;
            if (y + m_lineHeight < 0.0 || y > height())
                continue;
            const QString number = QString::number(line + 1);
            const qreal baseline = y + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
            const qreal numberWidth = metrics.horizontalAdvance(number);
            painter->setOpacity(line == caretLine ? 1.0 : 0.6);
            painter->setPen(line == caretLine ? m_foregroundColor : m_lineNumberColor);
            painter->drawText(QPointF(right - numberWidth, baseline), number);
        }
        painter->restore();
    }
}
