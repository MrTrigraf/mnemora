#include "literalsearch.h"

LiteralSearchScanner::LiteralSearchScanner(const QString &query, bool caseSensitive,
                                           bool wholeWord)
    : m_query(query)
    , m_caseSensitivity(caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive)
    , m_wholeWord(wholeWord)
    , m_valid(!query.isEmpty() && !query.contains(QLatin1Char('\n'))
              && !query.contains(QLatin1Char('\r')))
{
}

bool LiteralSearchScanner::isWordCharacter(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

bool LiteralSearchScanner::scanChunk(const QString &chunk, qint64 chunkBase, qint64 coreStart,
                                     qint64 coreEnd, qint64 *nextAllowedStart,
                                     const std::function<bool(const Match &)> &visitor) const
{
    if (!m_valid || chunk.isEmpty() || coreEnd <= coreStart)
        return true;

    const qint64 queryLen = queryLength();
    qint64 startGlobal = coreStart;
    if (nextAllowedStart)
        startGlobal = qMax(startGlobal, *nextAllowedStart);

    qsizetype local = static_cast<qsizetype>(qBound<qint64>(0, startGlobal - chunkBase, chunk.size()));
    const qsizetype coreEndLocal =
        static_cast<qsizetype>(qBound<qint64>(0, coreEnd - chunkBase, chunk.size()));

    while (local < coreEndLocal) {
        qsizetype idx = chunk.indexOf(m_query, local, m_caseSensitivity);
        if (idx < 0)
            break;
        const qint64 matchStart = chunkBase + idx;
        if (matchStart >= coreEnd)
            break;
        if (matchStart < coreStart) {
            local = idx + 1;
            continue;
        }
        if (nextAllowedStart && matchStart < *nextAllowedStart) {
            local = idx + 1;
            continue;
        }
        if (idx + queryLen > chunk.size())
            break;

        if (m_wholeWord) {
            const bool beforeWord = idx > 0 && isWordCharacter(chunk.at(idx - 1));
            const bool afterWord = idx + queryLen < chunk.size()
                                   && isWordCharacter(chunk.at(idx + queryLen));
            if (beforeWord || afterWord) {
                local = idx + 1;
                continue;
            }
        }

        const Match match{matchStart, queryLen};
        if (nextAllowedStart)
            *nextAllowedStart = matchStart + queryLen;
        if (visitor && !visitor(match))
            return false;

        qint64 nextLocal = static_cast<qint64>(idx) + queryLen;
        if (nextAllowedStart)
            nextLocal = qMax(nextLocal, *nextAllowedStart - chunkBase);
        if (nextLocal >= chunk.size())
            break;
        local = static_cast<qsizetype>(qMax<qint64>(0, nextLocal));
    }
    return true;
}

QVector<LiteralSearchScanner::Match> LiteralSearchScanner::findInLine(const QString &lineText,
                                                                      qint64 lineStart) const
{
    QVector<Match> matches;
    if (!m_valid)
        return matches;
    qint64 nextAllowed = lineStart;
    scanChunk(lineText, lineStart, lineStart, lineStart + lineText.size(), &nextAllowed,
              [&matches](const Match &match) {
                  matches.append(match);
                  return true;
              });
    return matches;
}
