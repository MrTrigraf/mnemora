#include "editoritem.h"
#include "highlighter.h"
#include "lexer.h"
#include "searchcontroller.h"
#include "textdocument.h"

#include <QClipboard>
#include <QCursor>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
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
    m_lineHeight = std::ceil(metrics.height() * 1.5);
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
    const qreal x = leftPadding() + columnX(lineText, m_cursor - lineStart) - m_xOffset;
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
    const qreal available = qMax<qreal>(20.0, width() - leftPadding() - rightPadding());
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
    const qint64 lineStart = m_document->lineStart(line);
    const QString lineText = m_document->lineText(line);
    const QString display = displayLine(lineText);
    const QFontMetricsF metrics(m_font);
    const qreal target = point.x() - leftPadding() + m_xOffset;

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
    const qreal x0 = leftPadding() - m_xOffset;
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
    const qint64 selStart = selectionStart();
    const qint64 selEnd = selectionEnd();
    const int caretLine = m_document->lineForOffset(m_cursor);

    for (int line = firstLine; line <= lastLine; ++line) {
        const qreal y = topPadding() + static_cast<qreal>(line) * m_lineHeight - m_scrollY;
        if (y + m_lineHeight < 0.0 || y > height())
            continue;
        if (line == caretLine && selStart == selEnd)
            painter->fillRect(QRectF(0.0, y, width(), m_lineHeight), m_currentLineColor);
        drawLine(painter, line, selStart, selEnd);
    }

    QPointF caret = cursorPoint();
    if (!m_preedit.isEmpty()) {
        const QFontMetricsF metrics(m_font);
        const qreal baseline = caret.y() + (m_lineHeight - metrics.height()) / 2.0 + metrics.ascent();
        painter->setPen(m_caretColor);
        painter->drawText(QPointF(caret.x(), baseline), m_preedit);
        const qreal width = metrics.horizontalAdvance(m_preedit);
        painter->fillRect(QRectF(caret.x(), caret.y() + m_lineHeight - 3.0, width, 2.0), m_caretColor);
        caret.setX(caret.x() + width);
    }

    if (hasActiveFocus() && m_caretVisible) {
        painter->fillRect(QRectF(caret.x(), caret.y() + 3.0, 2.0, m_lineHeight - 6.0), m_caretColor);
    }
}
