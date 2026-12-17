#pragma once

#include "textdocument.h"

#include <QColor>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>

class EditorItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(TextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor WRITE setForegroundColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor caretColor READ caretColor WRITE setCaretColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor currentLineColor READ currentLineColor WRITE setCurrentLineColor NOTIFY colorsChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontChanged)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize NOTIFY fontChanged)
    Q_PROPERTY(qreal scrollY READ scrollY WRITE setScrollY NOTIFY scrollChanged)
    Q_PROPERTY(qreal maxScrollY READ maxScrollY NOTIFY layoutChanged)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(int cursorLine READ cursorLine NOTIFY cursorChanged)
    Q_PROPERTY(int cursorColumn READ cursorColumn NOTIFY cursorChanged)
    Q_PROPERTY(int selectionLength READ selectionLength NOTIFY cursorChanged)

public:
    explicit EditorItem(QQuickItem *parent = nullptr);

    TextDocument *document() const { return m_document; }
    void setDocument(TextDocument *document);

    QColor backgroundColor() const { return m_backgroundColor; }
    QColor foregroundColor() const { return m_foregroundColor; }
    QColor selectionColor() const { return m_selectionColor; }
    QColor caretColor() const { return m_caretColor; }
    QColor currentLineColor() const { return m_currentLineColor; }
    void setBackgroundColor(const QColor &color);
    void setForegroundColor(const QColor &color);
    void setSelectionColor(const QColor &color);
    void setCaretColor(const QColor &color);
    void setCurrentLineColor(const QColor &color);

    QString fontFamily() const { return m_fontFamily; }
    int fontPixelSize() const { return m_fontPixelSize; }
    void setFontFamily(const QString &family);
    void setFontPixelSize(int size);

    qreal scrollY() const { return m_scrollY; }
    void setScrollY(qreal value);
    qreal maxScrollY() const;
    qreal contentHeight() const;

    int cursorLine() const;
    int cursorColumn() const;
    int selectionLength() const;

    Q_INVOKABLE void focusEditor();
    Q_INVOKABLE void ensureCursorVisible();

    void paint(QPainter *painter) override;

signals:
    void documentChanged();
    void colorsChanged();
    void fontChanged();
    void scrollChanged();
    void layoutChanged();
    void cursorChanged();
    void saveRequested();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

private:
    qreal lineHeight() const { return m_lineHeight; }
    qreal leftPadding() const { return 18.0; }
    qreal topPadding() const { return 14.0; }
    qreal rightPadding() const { return 18.0; }

    void recomputeFont();
    void clampScroll();
    void resetView();
    void onContentChanged();
    void onDocumentReset();
    void onMetadataChanged();
    void updateCursorMetrics();
    void restartBlink();
    void setCaret(qint64 offset, bool extendSelection);
    void clearSelection();
    void replaceSelection(const QString &text);
    void deleteSelection();
    void copySelection() const;
    void cutSelection();
    void pasteClipboard();
    qint64 selectionStart() const;
    qint64 selectionEnd() const;
    qint64 positionAt(const QPointF &point) const;
    qreal columnX(const QString &line, qint64 column) const;
    static QString displayLine(const QString &line);
    static qsizetype displayColumn(const QString &line, qint64 column);
    qint64 previousCharacter(qint64 pos) const;
    qint64 nextCharacter(qint64 pos) const;
    qint64 wordLeft(qint64 pos) const;
    qint64 wordRight(qint64 pos) const;
    QPointF cursorPoint() const;
    void selectWordAt(qint64 pos);
    void drawLine(QPainter *painter, int line, qint64 selStart, qint64 selEnd);

    QPointer<TextDocument> m_document;
    QColor m_backgroundColor{QStringLiteral("#16161A")};
    QColor m_foregroundColor{QStringLiteral("#C8C8D0")};
    QColor m_selectionColor{QStringLiteral("#343441")};
    QColor m_caretColor{QStringLiteral("#FFD60A")};
    QColor m_currentLineColor{QStringLiteral("#1D1D24")};

    QFont m_font;
    QString m_fontFamily;
    int m_fontPixelSize = 15;
    qreal m_lineHeight = 24.0;
    qreal m_ascent = 15.0;

    qint64 m_cursor = 0;
    qint64 m_anchor = 0;
    qreal m_scrollY = 0.0;
    qreal m_xOffset = 0.0;
    QString m_preedit;
    QTimer m_blinkTimer;
    bool m_caretVisible = true;
    bool m_dragging = false;
};
