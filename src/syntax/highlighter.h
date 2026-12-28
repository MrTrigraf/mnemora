#pragma once

#include "language.h"
#include "lexer.h"
#include "textdocument.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVector>

class Highlighter : public QObject {
    Q_OBJECT

public:
    static constexpr int MaxHighlightLineLength = 64 * 1024;
    static constexpr int InitialBudgetMs = 2;
    static constexpr int ChunkBudgetMs = 4;

    explicit Highlighter(QObject *parent = nullptr);

    void setDocument(TextDocument *document);
    TextDocument *document() const { return m_document; }
    void setLanguage(LanguageId language);
    LanguageId language() const { return m_language; }

    bool isEnabled() const;
    void setLargeFileOverride(bool allow);
    bool largeFileOverride() const { return m_largeFileOverride; }
    void requestLines(int firstLine, int lastLine);
    QVector<Token> tokensForLine(int line) const;
    bool isLineStateReady(int line) const;
    LexerState lineStartState(int line) const;

    void invalidateFromOffset(qint64 offset);
    void invalidateFromLine(int line);
    void reset();

signals:
    void updated();

private:
    void processBudget(int budgetMs);
    void scheduleTimer();
    void onTimer();

    QPointer<TextDocument> m_document;
    LanguageId m_language = LanguageId::Plain;
    QVector<LexerState> m_states;
    mutable QHash<int, QVector<Token>> m_tokenCache;
    int m_targetLine = -1;
    bool m_allowImmediate = true;
    bool m_largeFileOverride = false;
    bool m_lastDisabled = false;
    QTimer m_timer;
};
