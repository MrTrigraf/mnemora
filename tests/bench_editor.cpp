#include "highlighter.h"
#include "language.h"
#include "literalsearch.h"
#include "textdocument.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTextStream>
#include <QVector>

namespace {

QString makeText(qint64 targetCharacters)
{
    QString text;
    text.reserve(static_cast<qsizetype>(targetCharacters));
    const QString unit = QStringLiteral(
        "line 0001: key = value; // fast viewport editor benchmark\n"
        "line 0002: another_key = another_value; // plain text stays plain\n"
        "line 0003: third = 3; // the quick brown fox jumps over the lazy dog\n"
        "line 0004: fourth = 4; // 0123456789 abcdefghijklmnopqrstuvwxyz\n");
    while (text.size() + unit.size() <= targetCharacters)
        text.append(unit);
    while (text.size() < targetCharacters)
        text.append(QLatin1Char('x'));
    return text;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QVector<int> sizes;
    for (int i = 1; i < argc; ++i) {
        bool ok = false;
        const int mib = QString::fromLocal8Bit(argv[i]).toInt(&ok);
        if (ok && mib > 0)
            sizes.append(mib);
    }
    if (sizes.isEmpty())
        sizes = {1, 10, 50, 100};

    QTextStream out(stdout);
    out << "size_mib\tchars\tlines\topen_ms\tedit50_ms\tviewport2000_ms\tserialize_ms\tsearch_ms\thighlight_ms\thighlight_forced_ms\n";

    for (int mib : sizes) {
        const qint64 target = static_cast<qint64>(mib) * 1024 * 1024;
        const QString text = makeText(target);

        TextDocument document;
        QElapsedTimer timer;
        timer.start();
        document.loadSynthetic(text);
        const qreal openMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        timer.restart();
        constexpr int edits = 50;
        for (int i = 0; i < edits; ++i) {
            const qint64 pos = (document.length() * (i + 1)) / (edits + 1);
            document.edit(pos, 0, QStringLiteral("X"));
        }
        const qreal editMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        timer.restart();
        constexpr int viewReads = 2000;
        qint64 checksum = 0;
        for (int i = 0; i < viewReads; ++i) {
            const int line = static_cast<int>((static_cast<qint64>(i) * 7919) % document.lineCount());
            checksum += document.lineText(line).size();
        }
        const qreal viewportMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        QByteArray serialized;
        timer.restart();
        document.serializeBytes(&serialized, true);
        const qreal serializeMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        timer.restart();
        const LiteralSearchScanner scanner(QStringLiteral("third"), true, false);
        qint64 searchChecksum = 0;
        const qint64 docLen = document.length();
        const qint64 context = scanner.contextSize();
        qint64 coreStart = 0;
        qint64 nextAllowed = 0;
        while (coreStart < docLen) {
            const qint64 coreEnd = qMin(docLen, coreStart + LiteralSearchScanner::WindowSize);
            const qint64 chunkBase = qMax<qint64>(0, coreStart - context);
            const qint64 chunkEnd = qMin(docLen, coreEnd + context);
            const QString chunk = document.slice(chunkBase, chunkEnd - chunkBase);
            scanner.scanChunk(chunk, chunkBase, coreStart, coreEnd, &nextAllowed,
                              [&searchChecksum](const LiteralSearchScanner::Match &match) {
                                  searchChecksum += match.start;
                                  return true;
                              });
            coreStart = coreEnd;
            nextAllowed = qMax(nextAllowed, coreStart);
        }
        const qreal searchMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        timer.restart();
        Highlighter highlighter;
        highlighter.setDocument(&document);
        highlighter.setLanguage(LanguageId::Cpp);
        const int lastViewportLine = qMin(document.lineCount() - 1, 60);
        highlighter.requestLines(0, lastViewportLine);
        qint64 highlightChecksum = 0;
        for (int line = 0; line <= lastViewportLine; ++line)
            highlightChecksum += highlighter.tokensForLine(line).size();
        const qreal highlightMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        timer.restart();
        Highlighter forcedHighlighter;
        forcedHighlighter.setDocument(&document);
        forcedHighlighter.setLanguage(LanguageId::Cpp);
        forcedHighlighter.setLargeFileOverride(true);
        forcedHighlighter.requestLines(0, lastViewportLine);
        qint64 forcedHighlightChecksum = 0;
        for (int line = 0; line <= lastViewportLine; ++line)
            forcedHighlightChecksum += forcedHighlighter.tokensForLine(line).size();
        const qreal forcedHighlightMs = static_cast<qreal>(timer.nsecsElapsed()) / 1e6;

        if (checksum < 0 || serialized.isEmpty() || searchChecksum < 0 || highlightChecksum < 0
            || forcedHighlightChecksum < 0)
            return 2;

        out << mib << '\t' << document.length() << '\t' << document.lineCount() << '\t'
            << QString::number(openMs, 'f', 1) << '\t'
            << QString::number(editMs, 'f', 1) << '\t'
            << QString::number(viewportMs, 'f', 2) << '\t'
            << QString::number(serializeMs, 'f', 1) << '\t'
            << QString::number(searchMs, 'f', 2) << '\t'
            << QString::number(highlightMs, 'f', 2) << '\t'
            << QString::number(forcedHighlightMs, 'f', 2) << '\n';
        out.flush();
    }
    return 0;
}
