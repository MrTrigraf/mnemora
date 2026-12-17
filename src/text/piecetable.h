#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

// Text storage with 64-bit offsets: original buffer + append-only added
// buffer, connected by a piece list. A line-start index is maintained
// incrementally so the editor can address lines without materializing the
// whole document.
class PieceTable {
public:
    PieceTable();
    explicit PieceTable(const QString &text);

    void setText(const QString &text);
    void clear();

    qint64 length() const { return m_length; }
    bool isEmpty() const { return m_length == 0; }

    QString toText() const;
    QString slice(qint64 offset, qint64 length) const;

    // Replaces [pos, pos + removeLength) with insertText. Positions are UTF-16
    // code units in the internal normalized form (LF line endings).
    void replace(qint64 pos, qint64 removeLength, const QString &insertText);

    int pieceCount() const { return m_pieces.size(); }

    int lineCount() const { return m_lineStarts.size(); }
    int lineForOffset(qint64 offset) const;
    qint64 lineStart(int line) const;
    qint64 lineEnd(int line) const;
    QString lineText(int line) const;

private:
    struct Piece {
        enum class Source { Original, Added };
        Source source = Source::Original;
        qint64 start = 0;
        qint64 length = 0;
    };

    static int lineForOffsetIn(const QVector<qint64> &starts, qint64 offset);
    void rebuildLineIndex();
    QString bufferSlice(const Piece &piece, qint64 localStart, qint64 take) const;

    QString m_original;
    QString m_added;
    QVector<Piece> m_pieces;
    QVector<qint64> m_lineStarts;
    qint64 m_length = 0;
};
