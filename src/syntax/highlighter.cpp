#include "highlighter.h"
#include "textdocument.h"

#include <QElapsedTimer>

Highlighter::Highlighter(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(0);
    connect(&m_timer, &QTimer::timeout, this, &Highlighter::onTimer);
}

void Highlighter::setDocument(TextDocument *document)
{
    if (m_document == document)
        return;
    if (m_document)
        disconnect(m_document, nullptr, this, nullptr);
    m_document = document;
    if (m_document) {
        connect(m_document, &TextDocument::contentInvalidatedFrom,
                this, &Highlighter::invalidateFromOffset);
        connect(m_document, &TextDocument::documentReset, this, &Highlighter::reset);
        connect(m_document, &TextDocument::metadataChanged, this, [this] {
            if (!m_document)
                return;
            const bool disabled = m_document->isLargeFileMode() && !m_largeFileOverride;
            if (disabled != m_lastDisabled) {
                m_lastDisabled = disabled;
                reset();
            }
        });
    }
    reset();
}

void Highlighter::setLanguage(LanguageId language)
{
    if (m_language == language)
        return;
    m_language = language;
    reset();
}

bool Highlighter::isEnabled() const
{
    return m_document && m_language != LanguageId::Plain
           && (!m_document->isLargeFileMode() || m_largeFileOverride);
}

void Highlighter::setLargeFileOverride(bool allow)
{
    if (m_largeFileOverride == allow)
        return;
    m_largeFileOverride = allow;
    reset();
}

void Highlighter::reset()
{
    m_timer.stop();
    m_states.clear();
    m_tokenCache.clear();
    m_targetLine = -1;
    m_allowImmediate = true;
    if (m_document)
        m_lastDisabled = m_document->isLargeFileMode() && !m_largeFileOverride;
    if (isEnabled())
        m_states.append(LexerState{});
    emit updated();
}

bool Highlighter::isLineStateReady(int line) const
{
    if (!isEnabled() || line < 0)
        return false;
    if (m_document && line >= m_document->lineCount())
        return false;
    return line < m_states.size();
}

LexerState Highlighter::lineStartState(int line) const
{
    if (line >= 0 && line < m_states.size())
        return m_states.at(line);
    return LexerState{};
}

void Highlighter::invalidateFromLine(int line)
{
    if (!isEnabled())
        return;
    line = qMax(0, line);
    if (m_states.size() > line + 1)
        m_states.resize(line + 1);
    if (!m_tokenCache.isEmpty()) {
        for (auto it = m_tokenCache.begin(); it != m_tokenCache.end();) {
            if (it.key() >= line)
                it = m_tokenCache.erase(it);
            else
                ++it;
        }
    }
    m_allowImmediate = true;
}

void Highlighter::invalidateFromOffset(qint64 offset)
{
    if (!isEnabled() || !m_document)
        return;
    const int line = m_document->lineForOffset(qMax<qint64>(0, offset));
    invalidateFromLine(line);
}

void Highlighter::scheduleTimer()
{
    if (isEnabled() && !m_timer.isActive())
        m_timer.start();
}

void Highlighter::requestLines(int firstLine, int lastLine)
{
    if (!isEnabled() || !m_document)
        return;
    const int lineCount = m_document->lineCount();
    if (lineCount <= 0)
        return;
    firstLine = qMax(0, firstLine);
    lastLine = qMin(lineCount - 1, lastLine);
    if (firstLine > lastLine)
        return;

    m_targetLine = qMax(m_targetLine, lastLine);
    if (static_cast<int>(m_states.size()) > lastLine) {
        // All requested start states are already cached.
        return;
    }

    if (m_allowImmediate) {
        m_allowImmediate = false;
        processBudget(InitialBudgetMs);
    }
    if (static_cast<int>(m_states.size()) <= qMin(m_targetLine, lineCount - 1))
        scheduleTimer();
}

QVector<Token> Highlighter::tokensForLine(int line) const
{
    if (!isEnabled() || !m_document)
        return {};
    if (line < 0 || line >= m_document->lineCount() || line >= m_states.size())
        return {};
    const auto cached = m_tokenCache.constFind(line);
    if (cached != m_tokenCache.constEnd())
        return cached.value();
    const QString text = m_document->lineText(line);
    if (text.size() > MaxHighlightLineLength)
        return {};
    QVector<Token> tokens;
    lexLine(m_language, text, m_states.at(line), &tokens);
    if (m_tokenCache.size() >= 4096)
        m_tokenCache.clear();
    m_tokenCache.insert(line, tokens);
    return tokens;
}

void Highlighter::processBudget(int budgetMs)
{
    if (!isEnabled() || !m_document)
        return;
    const int lineCount = m_document->lineCount();
    if (lineCount <= 0 || m_targetLine < 0)
        return;

    const int target = qMin(m_targetLine, lineCount - 1);
    QElapsedTimer timer;
    timer.start();
    int added = 0;
    while (static_cast<int>(m_states.size()) <= target) {
        const int line = m_states.size() - 1;
        if (line >= lineCount)
            break;
        const QString text = m_document->lineText(line);
        LexerState next;
        if (text.size() <= MaxHighlightLineLength)
            next = lexLine(m_language, text, m_states.last(), nullptr);
        m_states.append(next);
        ++added;
        if (timer.nsecsElapsed() >= static_cast<qint64>(budgetMs) * 1000000LL)
            break;
    }
    if (added > 0)
        emit updated();
}

void Highlighter::onTimer()
{
    if (!isEnabled() || !m_document)
        return;
    processBudget(ChunkBudgetMs);
    const int lineCount = m_document ? m_document->lineCount() : 0;
    if (isEnabled() && m_targetLine >= 0
        && static_cast<int>(m_states.size()) <= qMin(m_targetLine, lineCount - 1))
        scheduleTimer();
}
