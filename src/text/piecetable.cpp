#include "piecetable.h"

#include <QStringView>
#include <utility>

PieceTable::PieceTable()
{
    m_lineStarts = {0};
}

PieceTable::PieceTable(const QString &text)
{
    setText(text);
}

void PieceTable::setText(const QString &text)
{
    m_original = text;
    m_added.clear();
    m_pieces.clear();
    m_length = text.size();
    if (m_length > 0)
        m_pieces.append(Piece{Piece::Source::Original, 0, m_length});
    rebuildLineIndex();
}

void PieceTable::clear()
{
    setText(QString());
}

void PieceTable::rebuildLineIndex()
{
    m_lineStarts.clear();
    m_lineStarts.append(0);
    const QChar *data = m_original.constData();
    const qsizetype n = m_original.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (data[i].unicode() == '\n')
            m_lineStarts.append(i + 1);
    }
}

QString PieceTable::bufferSlice(const Piece &piece, qint64 localStart, qint64 take) const
{
    if (take <= 0)
        return {};
    const QString &buffer = piece.source == Piece::Source::Original ? m_original : m_added;
    return buffer.mid(static_cast<qsizetype>(piece.start + localStart), static_cast<qsizetype>(take));
}

QString PieceTable::slice(qint64 offset, qint64 length) const
{
    if (offset < 0)
        offset = 0;
    if (offset >= m_length || length <= 0)
        return {};
    if (length > m_length - offset)
        length = m_length - offset;

    QString result;
    result.reserve(static_cast<qsizetype>(length));
    qint64 cursor = 0;
    const qint64 end = offset + length;

    for (const Piece &piece : m_pieces) {
        const qint64 pieceStart = cursor;
        const qint64 pieceEnd = cursor + piece.length;
        cursor = pieceEnd;

        if (pieceEnd <= offset)
            continue;
        if (pieceStart >= end)
            break;

        const qint64 from = qMax(offset, pieceStart);
        const qint64 to = qMin(end, pieceEnd);
        result.append(bufferSlice(piece, from - pieceStart, to - from));
    }
    return result;
}

QString PieceTable::toText() const
{
    if (m_length == 0)
        return {};

    QString result;
    result.reserve(static_cast<qsizetype>(m_length));
    for (const Piece &piece : m_pieces) {
        const QString &buffer = piece.source == Piece::Source::Original ? m_original : m_added;
        result.append(QStringView(buffer).mid(static_cast<qsizetype>(piece.start),
                                              static_cast<qsizetype>(piece.length)));
    }
    return result;
}

int PieceTable::lineForOffsetIn(const QVector<qint64> &starts, qint64 offset)
{
    int low = 0;
    int high = starts.size();
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (starts[mid] <= offset)
            low = mid + 1;
        else
            high = mid;
    }
    return qMax(0, low - 1);
}

int PieceTable::lineForOffset(qint64 offset) const
{
    if (offset < 0)
        offset = 0;
    if (offset > m_length)
        offset = m_length;
    return lineForOffsetIn(m_lineStarts, offset);
}

qint64 PieceTable::lineStart(int line) const
{
    if (m_lineStarts.isEmpty())
        return 0;
    return m_lineStarts.at(qBound(0, line, m_lineStarts.size() - 1));
}

qint64 PieceTable::lineEnd(int line) const
{
    if (m_lineStarts.isEmpty())
        return 0;
    const int clamped = qBound(0, line, m_lineStarts.size() - 1);
    if (clamped + 1 < m_lineStarts.size())
        return m_lineStarts.at(clamped + 1) - 1;
    return m_length;
}

QString PieceTable::lineText(int line) const
{
    if (m_lineStarts.isEmpty())
        return {};
    const int clamped = qBound(0, line, m_lineStarts.size() - 1);
    const qint64 start = m_lineStarts.at(clamped);
    const qint64 end = clamped + 1 < m_lineStarts.size() ? m_lineStarts.at(clamped + 1) - 1 : m_length;
    if (end <= start)
        return {};
    return slice(start, end - start);
}

void PieceTable::replace(qint64 pos, qint64 removeLength, const QString &insertText)
{
    if (pos < 0)
        pos = 0;
    if (pos > m_length)
        pos = m_length;
    if (removeLength < 0)
        removeLength = 0;
    if (removeLength > m_length - pos)
        removeLength = m_length - pos;
    if (removeLength == 0 && insertText.isEmpty())
        return;

    const qint64 oldLength = m_length;
    const qint64 oldEnd = pos + removeLength;

    qint64 addedStart = 0;
    if (!insertText.isEmpty()) {
        addedStart = m_added.size();
        m_added.append(insertText);
    }

    QVector<Piece> updated;
    updated.reserve(m_pieces.size() + 3);
    const auto appendPiece = [&updated](const Piece &candidate) {
        if (candidate.length <= 0)
            return;
        if (!updated.isEmpty()) {
            Piece &last = updated.last();
            if (last.source == candidate.source && last.start + last.length == candidate.start) {
                last.length += candidate.length;
                return;
            }
        }
        updated.append(candidate);
    };

    bool inserted = false;
    qint64 cursor = 0;
    for (const Piece &piece : std::as_const(m_pieces)) {
        const qint64 pieceStart = cursor;
        const qint64 pieceEnd = cursor + piece.length;
        cursor = pieceEnd;

        if (pieceEnd <= pos) {
            appendPiece(piece);
            continue;
        }
        if (pieceStart >= oldEnd) {
            if (!inserted) {
                if (!insertText.isEmpty())
                    appendPiece(Piece{Piece::Source::Added, addedStart, static_cast<qint64>(insertText.size())});
                inserted = true;
            }
            appendPiece(piece);
            continue;
        }

        if (pieceStart < pos)
            appendPiece(Piece{piece.source, piece.start, pos - pieceStart});

        if (!inserted) {
            if (!insertText.isEmpty())
                appendPiece(Piece{Piece::Source::Added, addedStart, static_cast<qint64>(insertText.size())});
            inserted = true;
        }

        if (pieceEnd > oldEnd) {
            const qint64 skip = oldEnd - pieceStart;
            appendPiece(Piece{piece.source, piece.start + skip, pieceEnd - oldEnd});
        }
    }

    if (!inserted && !insertText.isEmpty())
        appendPiece(Piece{Piece::Source::Added, addedStart, static_cast<qint64>(insertText.size())});

    m_pieces = std::move(updated);
    m_length = oldLength - removeLength + static_cast<qint64>(insertText.size());

    // Rebuild line starts for the changed range and shift untouched suffix
    // starts by the code-unit delta. The prefix and suffix stay in place.
    const int oldSize = m_lineStarts.size();
    const int firstLine = lineForOffsetIn(m_lineStarts, pos);
    const int oldEndLine = lineForOffsetIn(m_lineStarts, oldEnd);
    const int nextLine = oldEndLine + 1;
    const qint64 lineStartOffset = m_lineStarts.at(firstLine);
    const bool hasSuffix = nextLine < oldSize;
    const qint64 suffixStart = hasSuffix ? m_lineStarts.at(nextLine) : oldLength;
    const qint64 suffixLength = suffixStart - oldEnd;
    const qint64 delta = static_cast<qint64>(insertText.size()) - removeLength;
    const qint64 insertedLength = static_cast<qint64>(insertText.size());
    const qint64 segmentLength = (pos - lineStartOffset) + insertedLength + suffixLength;

    const QString segment = slice(lineStartOffset, segmentLength);
    const int prefixCount = firstLine + 1;
    const int suffixCount = oldSize - nextLine;
    QVector<qint64> middleStarts;
    middleStarts.reserve(qMax(0, oldEndLine - firstLine) + 4);
    const qint64 newSuffixStart = suffixStart + delta;
    for (qsizetype i = 0; i < segment.size(); ++i) {
        if (segment.at(i) != QLatin1Char('\n'))
            continue;
        const qint64 nextStart = lineStartOffset + i + 1;
        if (hasSuffix && nextStart >= newSuffixStart)
            continue;
        middleStarts.append(nextStart);
    }

    const int newSuffixIndex = prefixCount + middleStarts.size();
    const int newSize = newSuffixIndex + suffixCount;
    if (suffixCount > 0 && newSuffixIndex < nextLine) {
        for (int i = 0; i < suffixCount; ++i)
            m_lineStarts[newSuffixIndex + i] = m_lineStarts[nextLine + i] + delta;
    } else if (suffixCount > 0 && newSuffixIndex == nextLine) {
        for (int i = 0; i < suffixCount; ++i)
            m_lineStarts[nextLine + i] += delta;
    }
    if (newSize != oldSize)
        m_lineStarts.resize(newSize);
    if (suffixCount > 0 && newSuffixIndex > nextLine) {
        for (int i = suffixCount - 1; i >= 0; --i)
            m_lineStarts[newSuffixIndex + i] = m_lineStarts[nextLine + i] + delta;
    }
    for (int i = 0; i < middleStarts.size(); ++i)
        m_lineStarts[prefixCount + i] = middleStarts.at(i);
}
