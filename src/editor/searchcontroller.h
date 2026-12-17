#pragma once

#include "literalsearch.h"
#include "textdocument.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVector>

class SearchController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool replaceMode READ replaceMode NOTIFY replaceModeChanged)
    Q_PROPERTY(QString query READ query NOTIFY queryChanged)
    Q_PROPERTY(QString replacement READ replacement NOTIFY replacementChanged)
    Q_PROPERTY(bool caseSensitive READ caseSensitive NOTIFY searchOptionsChanged)
    Q_PROPERTY(bool wholeWord READ wholeWord NOTIFY searchOptionsChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int matchCount READ matchCount NOTIFY matchCountChanged)
    Q_PROPERTY(bool hasCurrentMatch READ hasCurrentMatch NOTIFY currentMatchChanged)
    Q_PROPERTY(qint64 currentStart READ currentStart NOTIFY currentMatchChanged)
    Q_PROPERTY(qint64 currentLength READ currentLength NOTIFY currentMatchChanged)
    Q_PROPERTY(bool replaceAllConfirmVisible READ replaceAllConfirmVisible NOTIFY replaceAllConfirmVisibleChanged)
    Q_PROPERTY(int replaceAllCount READ replaceAllCount NOTIFY replaceAllCountChanged)
    Q_PROPERTY(bool replaceAllRunning READ replaceAllRunning NOTIFY replaceAllRunningChanged)

public:
    explicit SearchController(TextDocument *document = nullptr, QObject *parent = nullptr);
    ~SearchController() override;

    void setDocument(TextDocument *document);
    TextDocument *document() const { return m_document; }

    bool active() const { return m_active; }
    bool replaceMode() const { return m_replaceMode; }
    QString query() const { return m_query; }
    QString replacement() const { return m_replacement; }
    bool caseSensitive() const { return m_caseSensitive; }
    bool wholeWord() const { return m_wholeWord; }
    bool scanning() const { return m_scanning; }
    int matchCount() const { return m_matchCount; }
    bool hasCurrentMatch() const { return m_hasCurrentMatch; }
    qint64 currentStart() const { return m_currentStart; }
    qint64 currentLength() const { return m_currentLength; }
    bool replaceAllConfirmVisible() const { return m_replaceAllConfirmVisible; }
    int replaceAllCount() const { return m_replaceAllCount; }
    bool replaceAllRunning() const { return m_replaceAllRunning; }

    Q_INVOKABLE void openFind();
    Q_INVOKABLE void openReplace();
    Q_INVOKABLE void close();
    Q_INVOKABLE void findNext();
    Q_INVOKABLE void findPrevious();
    Q_INVOKABLE void replaceCurrent();
    Q_INVOKABLE void requestReplaceAll();
    Q_INVOKABLE void confirmReplaceAll();
    Q_INVOKABLE void cancelReplaceAll();
    Q_INVOKABLE void cancelReplaceAllRun();

    Q_INVOKABLE void setQuery(const QString &query);
    Q_INVOKABLE void setReplacement(const QString &replacement);
    Q_INVOKABLE void setCaseSensitive(bool caseSensitive);
    Q_INVOKABLE void setWholeWord(bool wholeWord);

    void setCursorOffset(qint64 offset);
    qint64 cursorOffset() const { return m_cursorOffset; }

    QVector<LiteralSearchScanner::Match> matchesForLine(int line) const;

signals:
    void activeChanged();
    void replaceModeChanged();
    void queryChanged();
    void replacementChanged();
    void searchOptionsChanged();
    void scanningChanged();
    void matchCountChanged();
    void currentMatchChanged();
    void replaceAllConfirmVisibleChanged();
    void replaceAllCountChanged();
    void replaceAllRunningChanged();
    void highlightsChanged();
    void matchActivated(qint64 start, qint64 length);

private:
    LiteralSearchScanner scanner() const;
    QString normalizedReplacement() const;
    void setScanning(bool scanning);
    void setMatchCount(int count);
    void setReplaceAllConfirmVisible(bool visible);
    void setReplaceAllCount(int count);
    void setReplaceAllRunning(bool running);
    void cancelPendingCount();
    void clearCurrentMatch();
    void activateMatch(const LiteralSearchScanner::Match &match);
    void scheduleCount();
    void startCountNow();
    void processCountChunk();
    bool findFirstFrom(qint64 origin, LiteralSearchScanner::Match *out) const;
    bool findFirstWithWrap(qint64 origin, LiteralSearchScanner::Match *out) const;
    bool findPreviousMatch(qint64 before, LiteralSearchScanner::Match *out) const;
    void findNextFromOffset(qint64 origin);
    void processReplaceChunk();
    void finishReplaceAll();
    void onDocumentContentChanged();
    void onDocumentReset();
    void resetForSearchChange();

    QPointer<TextDocument> m_document;
    QTimer m_debounce;
    QTimer m_countTimer;
    QTimer m_replaceTimer;

    bool m_active = false;
    bool m_replaceMode = false;
    QString m_query;
    QString m_replacement;
    bool m_caseSensitive = false;
    bool m_wholeWord = false;
    bool m_scanning = false;
    int m_matchCount = 0;
    bool m_hasCurrentMatch = false;
    qint64 m_currentStart = 0;
    qint64 m_currentLength = 0;
    qint64 m_cursorOffset = 0;
    bool m_replaceAllConfirmVisible = false;
    int m_replaceAllCount = 0;
    bool m_replaceAllRunning = false;
    bool m_confirmAfterCount = false;
    bool m_countComplete = false;
    qint64 m_countCoreStart = 0;
    qint64 m_countNextAllowed = 0;
    qint64 m_replacePos = 0;
    bool m_selfEdit = false;
};
