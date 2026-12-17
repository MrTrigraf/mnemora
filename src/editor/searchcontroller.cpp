#include "searchcontroller.h"
#include "textdocument.h"

#include <QElapsedTimer>
#include <limits>

namespace {
constexpr int CountDebounceMs = 200;
constexpr int ChunkBudgetMs = 4;
constexpr int MaxReplaceMatchesPerBatch = 256;

QString normalizeNewlines(const QString &text)
{
    if (!text.contains(QLatin1Char('\r')))
        return text;
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\r')) {
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n'))
                ++i;
            out.append(QLatin1Char('\n'));
        } else {
            out.append(text.at(i));
        }
    }
    return out;
}
} // namespace

SearchController::SearchController(TextDocument *document, QObject *parent)
    : QObject(parent)
    , m_document(document)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(CountDebounceMs);
    m_countTimer.setSingleShot(true);
    m_countTimer.setInterval(0);
    m_replaceTimer.setSingleShot(true);
    m_replaceTimer.setInterval(0);

    connect(&m_debounce, &QTimer::timeout, this, &SearchController::startCountNow);
    connect(&m_countTimer, &QTimer::timeout, this, &SearchController::processCountChunk);
    connect(&m_replaceTimer, &QTimer::timeout, this, &SearchController::processReplaceChunk);

    if (m_document) {
        connect(m_document, &TextDocument::contentChanged,
                this, &SearchController::onDocumentContentChanged);
        connect(m_document, &TextDocument::documentReset,
                this, &SearchController::onDocumentReset);
    }
}

SearchController::~SearchController()
{
    m_debounce.stop();
    m_countTimer.stop();
    m_replaceTimer.stop();
    if (m_document && m_document->isEditGroupActive())
        m_document->cancelEditGroup();
}

void SearchController::setDocument(TextDocument *document)
{
    if (m_document == document)
        return;
    if (m_document)
        disconnect(m_document, nullptr, this, nullptr);
    m_document = document;
    if (m_document) {
        connect(m_document, &TextDocument::contentChanged,
                this, &SearchController::onDocumentContentChanged);
        connect(m_document, &TextDocument::documentReset,
                this, &SearchController::onDocumentReset);
    }
    onDocumentReset();
}

LiteralSearchScanner SearchController::scanner() const
{
    return LiteralSearchScanner(m_query, m_caseSensitive, m_wholeWord);
}

QString SearchController::normalizedReplacement() const
{
    return normalizeNewlines(m_replacement);
}

void SearchController::setScanning(bool scanning)
{
    if (m_scanning == scanning)
        return;
    m_scanning = scanning;
    emit scanningChanged();
}

void SearchController::setMatchCount(int count)
{
    if (m_matchCount == count)
        return;
    m_matchCount = count;
    emit matchCountChanged();
}

void SearchController::setReplaceAllConfirmVisible(bool visible)
{
    if (m_replaceAllConfirmVisible == visible)
        return;
    m_replaceAllConfirmVisible = visible;
    emit replaceAllConfirmVisibleChanged();
}

void SearchController::setReplaceAllCount(int count)
{
    if (m_replaceAllCount == count)
        return;
    m_replaceAllCount = count;
    emit replaceAllCountChanged();
}

void SearchController::setReplaceAllRunning(bool running)
{
    if (m_replaceAllRunning == running)
        return;
    m_replaceAllRunning = running;
    emit replaceAllRunningChanged();
}

void SearchController::cancelPendingCount()
{
    m_debounce.stop();
    m_countTimer.stop();
    setScanning(false);
}

void SearchController::clearCurrentMatch()
{
    if (!m_hasCurrentMatch && m_currentStart == 0 && m_currentLength == 0)
        return;
    m_hasCurrentMatch = false;
    m_currentStart = 0;
    m_currentLength = 0;
    emit currentMatchChanged();
    emit highlightsChanged();
}

void SearchController::activateMatch(const LiteralSearchScanner::Match &match)
{
    m_hasCurrentMatch = true;
    m_currentStart = match.start;
    m_currentLength = match.length;
    emit currentMatchChanged();
    emit highlightsChanged();
    emit matchActivated(match.start, match.length);
}

void SearchController::resetForSearchChange()
{
    if (m_replaceAllRunning)
        cancelReplaceAllRun();
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
    m_countComplete = false;
    cancelPendingCount();
    clearCurrentMatch();
    setMatchCount(0);
    emit highlightsChanged();
}

void SearchController::scheduleCount()
{
    const LiteralSearchScanner scan = scanner();
    if (!m_active || !m_document || !scan.isValid()) {
        cancelPendingCount();
        m_countComplete = false;
        setMatchCount(0);
        return;
    }

    m_debounce.stop();
    m_countTimer.stop();
    m_countComplete = false;
    setMatchCount(0);
    setScanning(true);
    m_debounce.start();
}

void SearchController::startCountNow()
{
    const LiteralSearchScanner scan = scanner();
    if (!m_active || !m_document || !scan.isValid()) {
        cancelPendingCount();
        m_countComplete = false;
        setMatchCount(0);
        return;
    }
    m_debounce.stop();
    m_countTimer.stop();
    m_countComplete = false;
    m_countCoreStart = 0;
    m_countNextAllowed = 0;
    setMatchCount(0);
    setScanning(true);
    m_countTimer.start();
}

void SearchController::processCountChunk()
{
    const LiteralSearchScanner scan = scanner();
    if (!m_active || !m_document || !scan.isValid()) {
        cancelPendingCount();
        m_countComplete = false;
        return;
    }

    QElapsedTimer timer;
    timer.start();
    bool finished = false;
    const qint64 docLen = m_document->length();
    const qint64 context = scan.contextSize();

    do {
        if (m_countCoreStart >= docLen) {
            finished = true;
            break;
        }
        const qint64 coreStart = m_countCoreStart;
        const qint64 coreEnd = qMin(docLen, coreStart + LiteralSearchScanner::WindowSize);
        const qint64 chunkBase = qMax<qint64>(0, coreStart - context);
        const qint64 chunkEnd = qMin(docLen, coreEnd + context);
        const QString chunk = m_document->slice(chunkBase, chunkEnd - chunkBase);

        qint64 nextAllowed = qMax(m_countNextAllowed, coreStart);
        int added = 0;
        scan.scanChunk(chunk, chunkBase, coreStart, coreEnd, &nextAllowed,
                       [&added](const LiteralSearchScanner::Match &) {
                           if (added < std::numeric_limits<int>::max())
                               ++added;
                           return true;
                       });
        m_countNextAllowed = nextAllowed;
        m_countCoreStart = coreEnd;
        if (added > 0) {
            const int old = m_matchCount;
            const qint64 sum = static_cast<qint64>(m_matchCount) + added;
            m_matchCount = static_cast<int>(qMin<qint64>(sum, std::numeric_limits<int>::max()));
            if (m_matchCount != old)
                emit matchCountChanged();
        }
        if (m_countCoreStart >= docLen) {
            finished = true;
            break;
        }
    } while (timer.nsecsElapsed() < static_cast<qint64>(ChunkBudgetMs) * 1000000LL);

    if (!finished) {
        m_countTimer.start();
        return;
    }

    m_countComplete = true;
    setScanning(false);
    emit matchCountChanged();
    if (m_confirmAfterCount) {
        m_confirmAfterCount = false;
        if (m_matchCount > 0) {
            setReplaceAllCount(m_matchCount);
            setReplaceAllConfirmVisible(true);
        } else {
            setReplaceAllCount(0);
            setReplaceAllConfirmVisible(false);
        }
    }
}

void SearchController::setQuery(const QString &query)
{
    if (m_query == query)
        return;
    m_query = query;
    emit queryChanged();
    resetForSearchChange();
    if (m_active)
        scheduleCount();
}

void SearchController::setReplacement(const QString &replacement)
{
    if (m_replacement == replacement)
        return;
    m_replacement = replacement;
    emit replacementChanged();
}

void SearchController::setCaseSensitive(bool caseSensitive)
{
    if (m_caseSensitive == caseSensitive)
        return;
    m_caseSensitive = caseSensitive;
    emit searchOptionsChanged();
    resetForSearchChange();
    if (m_active)
        scheduleCount();
}

void SearchController::setWholeWord(bool wholeWord)
{
    if (m_wholeWord == wholeWord)
        return;
    m_wholeWord = wholeWord;
    emit searchOptionsChanged();
    resetForSearchChange();
    if (m_active)
        scheduleCount();
}

void SearchController::setCursorOffset(qint64 offset)
{
    if (!m_document) {
        m_cursorOffset = qMax<qint64>(0, offset);
        return;
    }
    m_cursorOffset = qBound<qint64>(0, offset, m_document->length());
}

void SearchController::openFind()
{
    const bool wasActive = m_active;
    m_active = true;
    if (!wasActive)
        emit activeChanged();
    if (m_replaceMode) {
        m_replaceMode = false;
        emit replaceModeChanged();
    }
    if (!m_countComplete) {
        if (!m_query.isEmpty() && scanner().isValid())
            scheduleCount();
        else {
            cancelPendingCount();
            setMatchCount(0);
        }
    }
}

void SearchController::openReplace()
{
    const bool wasActive = m_active;
    m_active = true;
    if (!wasActive)
        emit activeChanged();
    if (!m_replaceMode) {
        m_replaceMode = true;
        emit replaceModeChanged();
    }
    if (!m_countComplete) {
        if (!m_query.isEmpty() && scanner().isValid())
            scheduleCount();
        else {
            cancelPendingCount();
            setMatchCount(0);
        }
    }
}

void SearchController::close()
{
    if (m_replaceAllRunning)
        cancelReplaceAllRun();
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
    const bool wasScanning = m_scanning;
    m_debounce.stop();
    m_countTimer.stop();
    setScanning(false);
    if (wasScanning) {
        m_countComplete = false;
        setMatchCount(0);
    }
    clearCurrentMatch();
    if (m_active) {
        m_active = false;
        emit activeChanged();
    }
    if (m_replaceMode) {
        m_replaceMode = false;
        emit replaceModeChanged();
    }
    emit highlightsChanged();
}

bool SearchController::findFirstFrom(qint64 origin, LiteralSearchScanner::Match *out) const
{
    if (!m_document || !out)
        return false;
    const LiteralSearchScanner scan = scanner();
    if (!scan.isValid())
        return false;
    const qint64 docLen = m_document->length();
    origin = qBound<qint64>(0, origin, docLen);
    if (docLen == 0)
        return false;
    const qint64 context = scan.contextSize();
    qint64 coreStart = origin;
    qint64 nextAllowed = origin;
    while (coreStart < docLen) {
        const qint64 coreEnd = qMin(docLen, coreStart + LiteralSearchScanner::WindowSize);
        const qint64 chunkBase = qMax<qint64>(0, coreStart - context);
        const qint64 chunkEnd = qMin(docLen, coreEnd + context);
        const QString chunk = m_document->slice(chunkBase, chunkEnd - chunkBase);
        bool found = false;
        scan.scanChunk(chunk, chunkBase, coreStart, coreEnd, &nextAllowed,
                       [out, &found](const LiteralSearchScanner::Match &match) {
                           *out = match;
                           found = true;
                           return false;
                       });
        if (found)
            return true;
        coreStart = coreEnd;
        nextAllowed = qMax(nextAllowed, coreStart);
    }
    return false;
}

bool SearchController::findFirstWithWrap(qint64 origin, LiteralSearchScanner::Match *out) const
{
    if (!m_document || !out)
        return false;
    const qint64 docLen = m_document->length();
    origin = qBound<qint64>(0, origin, docLen);
    if (findFirstFrom(origin, out))
        return true;
    if (origin > 0)
        return findFirstFrom(0, out);
    return false;
}

bool SearchController::findPreviousMatch(qint64 before, LiteralSearchScanner::Match *out) const
{
    if (!m_document || !out)
        return false;
    const LiteralSearchScanner scan = scanner();
    if (!scan.isValid())
        return false;
    const qint64 docLen = m_document->length();
    if (docLen == 0)
        return false;
    before = qBound<qint64>(0, before, docLen);
    const qint64 context = scan.contextSize();
    qint64 coreStart = 0;
    qint64 nextAllowed = 0;
    bool haveAny = false;
    bool haveBefore = false;
    LiteralSearchScanner::Match lastAny;
    LiteralSearchScanner::Match lastBefore;

    while (coreStart < docLen) {
        const qint64 coreEnd = qMin(docLen, coreStart + LiteralSearchScanner::WindowSize);
        const qint64 chunkBase = qMax<qint64>(0, coreStart - context);
        const qint64 chunkEnd = qMin(docLen, coreEnd + context);
        const QString chunk = m_document->slice(chunkBase, chunkEnd - chunkBase);
        scan.scanChunk(chunk, chunkBase, coreStart, coreEnd, &nextAllowed,
                       [&](const LiteralSearchScanner::Match &match) {
                           lastAny = match;
                           haveAny = true;
                           if (match.start < before) {
                               lastBefore = match;
                               haveBefore = true;
                           }
                           return true;
                       });
        coreStart = coreEnd;
        nextAllowed = qMax(nextAllowed, coreStart);
    }

    if (haveBefore) {
        *out = lastBefore;
        return true;
    }
    if (haveAny) {
        *out = lastAny;
        return true;
    }
    return false;
}

void SearchController::findNextFromOffset(qint64 origin)
{
    LiteralSearchScanner::Match match;
    if (findFirstWithWrap(origin, &match))
        activateMatch(match);
    else
        clearCurrentMatch();
}

void SearchController::findNext()
{
    if (!m_document || !scanner().isValid())
        return;
    qint64 origin = m_cursorOffset;
    if (m_hasCurrentMatch && m_currentStart + m_currentLength <= m_document->length())
        origin = m_currentStart + m_currentLength;
    findNextFromOffset(origin);
}

void SearchController::findPrevious()
{
    if (!m_document || !scanner().isValid())
        return;
    const qint64 before = m_hasCurrentMatch ? m_currentStart : m_cursorOffset;
    LiteralSearchScanner::Match match;
    if (findPreviousMatch(before, &match))
        activateMatch(match);
    else
        clearCurrentMatch();
}

void SearchController::replaceCurrent()
{
    if (!m_document || m_replaceAllRunning || !scanner().isValid())
        return;
    if (!m_hasCurrentMatch) {
        findNext();
        if (!m_hasCurrentMatch)
            return;
    }
    if (m_currentStart < 0 || m_currentLength <= 0
        || m_currentStart + m_currentLength > m_document->length()) {
        clearCurrentMatch();
        findNext();
        if (!m_hasCurrentMatch)
            return;
    }

    const qint64 replaceStart = m_currentStart;
    const qint64 replaceLength = m_currentLength;
    const QString replacement = normalizedReplacement();
    m_debounce.stop();
    m_countTimer.stop();
    setScanning(false);
    m_countComplete = false;
    setMatchCount(0);
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
    clearCurrentMatch();

    m_selfEdit = true;
    m_document->edit(replaceStart, replaceLength, replacement);
    m_selfEdit = false;

    const qint64 insertEnd = replaceStart + replacement.size();
    m_cursorOffset = qBound<qint64>(0, insertEnd, m_document->length());
    scheduleCount();
    findNextFromOffset(insertEnd);
}

void SearchController::requestReplaceAll()
{
    if (!m_document || m_replaceAllRunning || !m_active || !scanner().isValid())
        return;
    if (m_replaceAllConfirmVisible)
        return;
    if (m_countComplete) {
        if (m_matchCount > 0) {
            setReplaceAllCount(m_matchCount);
            setReplaceAllConfirmVisible(true);
        } else {
            setReplaceAllCount(0);
            setReplaceAllConfirmVisible(false);
        }
        return;
    }
    m_confirmAfterCount = true;
    startCountNow();
}

void SearchController::cancelReplaceAll()
{
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
}

void SearchController::confirmReplaceAll()
{
    if (!m_document || m_replaceAllRunning || !m_replaceAllConfirmVisible)
        return;
    if (m_matchCount <= 0) {
        setReplaceAllConfirmVisible(false);
        return;
    }
    setReplaceAllConfirmVisible(false);
    m_confirmAfterCount = false;
    m_debounce.stop();
    m_countTimer.stop();
    setScanning(false);
    clearCurrentMatch();
    m_replacePos = 0;
    setReplaceAllRunning(true);
    m_document->beginEditGroup();
    m_replaceTimer.start();
}

void SearchController::processReplaceChunk()
{
    if (!m_document || !m_replaceAllRunning)
        return;
    const LiteralSearchScanner scan = scanner();
    if (!scan.isValid()) {
        finishReplaceAll();
        return;
    }

    const QString replacement = normalizedReplacement();
    const qint64 context = scan.contextSize();
    QElapsedTimer timer;
    timer.start();
    bool finished = false;

    do {
        const qint64 docLen = m_document->length();
        if (m_replacePos >= docLen) {
            finished = true;
            break;
        }
        const qint64 coreStart = m_replacePos;
        const qint64 coreEnd = qMin(docLen, coreStart + LiteralSearchScanner::WindowSize);
        const qint64 chunkBase = qMax<qint64>(0, coreStart - context);
        const qint64 chunkEnd = qMin(docLen, coreEnd + context);
        const QString chunk = m_document->slice(chunkBase, chunkEnd - chunkBase);

        QVector<LiteralSearchScanner::Match> matches;
        matches.reserve(MaxReplaceMatchesPerBatch);
        qint64 nextAllowed = coreStart;
        bool stoppedForCap = false;
        scan.scanChunk(chunk, chunkBase, coreStart, coreEnd, &nextAllowed,
                       [&](const LiteralSearchScanner::Match &match) {
                           if (matches.size() >= MaxReplaceMatchesPerBatch) {
                               stoppedForCap = true;
                               return false;
                           }
                           matches.append(match);
                           return true;
                       });

        qint64 delta = 0;
        for (int i = matches.size() - 1; i >= 0; --i) {
            const LiteralSearchScanner::Match &match = matches.at(i);
            m_document->edit(match.start, match.length, replacement);
            delta += replacement.size() - match.length;
        }

        qint64 processedEnd = coreEnd;
        if (!matches.isEmpty()) {
            const LiteralSearchScanner::Match &last = matches.last();
            const qint64 lastEnd = last.start + last.length;
            if (stoppedForCap)
                processedEnd = lastEnd;
            else
                processedEnd = qMax(coreEnd, lastEnd);
        }
        m_replacePos = qMax<qint64>(0, processedEnd + delta);
        if (m_replacePos >= m_document->length())
            finished = true;
    } while (!finished && timer.nsecsElapsed() < static_cast<qint64>(ChunkBudgetMs) * 1000000LL);

    if (finished)
        finishReplaceAll();
    else if (m_replaceAllRunning)
        m_replaceTimer.start();
}

void SearchController::finishReplaceAll()
{
    if (m_document && m_document->isEditGroupActive())
        m_document->endEditGroup();
    m_replaceTimer.stop();
    m_replacePos = 0;
    setReplaceAllRunning(false);
    clearCurrentMatch();
    scheduleCount();
    emit highlightsChanged();
}

void SearchController::cancelReplaceAllRun()
{
    if (!m_replaceAllRunning)
        return;
    m_replaceTimer.stop();
    if (m_document && m_document->isEditGroupActive())
        m_document->cancelEditGroup();
    m_replacePos = 0;
    setReplaceAllRunning(false);
    clearCurrentMatch();
    scheduleCount();
    emit highlightsChanged();
}

void SearchController::onDocumentContentChanged()
{
    if (m_selfEdit || m_replaceAllRunning)
        return;
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
    m_countComplete = false;
    cancelPendingCount();
    setMatchCount(0);
    clearCurrentMatch();
    emit highlightsChanged();
    if (m_active)
        scheduleCount();
}

void SearchController::onDocumentReset()
{
    m_cursorOffset = 0;
    if (m_replaceAllRunning)
        cancelReplaceAllRun();
    m_confirmAfterCount = false;
    setReplaceAllConfirmVisible(false);
    m_countComplete = false;
    cancelPendingCount();
    setMatchCount(0);
    clearCurrentMatch();
    emit highlightsChanged();
    if (m_active)
        scheduleCount();
}

QVector<LiteralSearchScanner::Match> SearchController::matchesForLine(int line) const
{
    if (!m_active || !m_document)
        return {};
    const LiteralSearchScanner scan = scanner();
    if (!scan.isValid())
        return {};
    if (line < 0 || line >= m_document->lineCount())
        return {};
    const qint64 lineStart = m_document->lineStart(line);
    const QString text = m_document->lineText(line);
    return scan.findInLine(text, lineStart);
}
