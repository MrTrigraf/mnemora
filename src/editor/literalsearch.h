#pragma once

#include <QString>
#include <QVector>
#include <Qt>
#include <functional>

class LiteralSearchScanner {
public:
    struct Match {
        qint64 start = 0;
        qint64 length = 0;
    };

    static constexpr qint64 WindowSize = 64 * 1024;

    LiteralSearchScanner(const QString &query = QString(), bool caseSensitive = false,
                         bool wholeWord = false);

    bool isValid() const { return m_valid; }
    bool isEmpty() const { return m_query.isEmpty(); }
    qint64 queryLength() const { return static_cast<qint64>(m_query.size()); }
    qint64 contextSize() const { return m_valid ? queryLength() + 1 : 0; }
    Qt::CaseSensitivity caseSensitivity() const { return m_caseSensitivity; }
    bool wholeWord() const { return m_wholeWord; }
    const QString &query() const { return m_query; }

    // Scans a chunk of text. The chunk contains document text starting at
    // chunkBase and includes context outside the core window. Only matches
    // whose start is in [coreStart, coreEnd) are reported. nextAllowedStart
    // prevents overlapping matches across adjacent windows and is updated.
    // Returns false when the visitor requested a stop.
    bool scanChunk(const QString &chunk, qint64 chunkBase, qint64 coreStart, qint64 coreEnd,
                   qint64 *nextAllowedStart,
                   const std::function<bool(const Match &)> &visitor) const;

    QVector<Match> findInLine(const QString &lineText, qint64 lineStart) const;

    static bool isWordCharacter(QChar c);

private:
    QString m_query;
    Qt::CaseSensitivity m_caseSensitivity = Qt::CaseInsensitive;
    bool m_wholeWord = false;
    bool m_valid = false;
};
