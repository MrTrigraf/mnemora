#pragma once

#include "language.h"
#include "markdownpreview.h"
#include "noteindex.h"
#include "searchcontroller.h"
#include "textdocument.h"
#include "../images/imagecache.h"

#include <QColor>
#include <QFont>
#include <QHash>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QVariantMap>

class Highlighter;
struct MarkdownTable;

class EditorItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(TextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor foregroundColor READ foregroundColor WRITE setForegroundColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor lineNumberColor READ lineNumberColor WRITE setLineNumberColor NOTIFY colorsChanged)
    Q_PROPERTY(bool previewEnabled READ previewEnabled WRITE setPreviewEnabled NOTIFY previewEnabledChanged)
    Q_PROPERTY(bool lineNumbersVisible READ lineNumbersVisible WRITE setLineNumbersVisible NOTIFY lineNumbersVisibleChanged)
    Q_PROPERTY(QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor caretColor READ caretColor WRITE setCaretColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor currentLineColor READ currentLineColor WRITE setCurrentLineColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor matchColor READ matchColor WRITE setMatchColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor currentMatchColor READ currentMatchColor WRITE setCurrentMatchColor NOTIFY colorsChanged)
    Q_PROPERTY(QString languageId READ languageId WRITE setLanguageId NOTIFY languageChanged)
    Q_PROPERTY(bool largeFileHighlightingEnabled READ largeFileHighlightingEnabled WRITE setLargeFileHighlightingEnabled NOTIFY largeFileHighlightingChanged)
    Q_PROPERTY(QString frontmatterLabel READ frontmatterLabel WRITE setFrontmatterLabel NOTIFY frontmatterLabelChanged)
    Q_PROPERTY(QVariantMap syntaxColors READ syntaxColors WRITE setSyntaxColors NOTIFY syntaxColorsChanged)
    Q_PROPERTY(QVariantMap paletteColors READ paletteColors WRITE setPaletteColors NOTIFY colorsChanged)
    Q_PROPERTY(NoteIndex *notes READ notes WRITE setNotes NOTIFY notesChanged)
    Q_PROPERTY(QObject *imageCacheObject READ imageCacheObject WRITE setImageCacheObject NOTIFY imageCacheChanged)
    Q_PROPERTY(QVariantMap imageLabels READ imageLabels WRITE setImageLabels NOTIFY imageLabelsChanged)
    Q_PROPERTY(bool completionActive READ completionActive NOTIFY completionChanged)
    Q_PROPERTY(SearchController *search READ search WRITE setSearch NOTIFY searchChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontChanged)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize NOTIFY fontChanged)
    Q_PROPERTY(qreal scrollY READ scrollY WRITE setScrollY NOTIFY scrollChanged)
    Q_PROPERTY(qreal maxScrollY READ maxScrollY NOTIFY layoutChanged)
    Q_PROPERTY(qreal contentHeight READ contentHeight NOTIFY layoutChanged)
    Q_PROPERTY(int cursorLine READ cursorLine NOTIFY cursorChanged)
    Q_PROPERTY(int cursorColumn READ cursorColumn NOTIFY cursorChanged)
    Q_PROPERTY(int selectionLength READ selectionLength NOTIFY cursorChanged)
    Q_PROPERTY(int selectionCharacters READ selectionCharacters NOTIFY cursorChanged)
    Q_PROPERTY(QRectF caretRect READ caretRect NOTIFY caretRectChanged)
    Q_PROPERTY(bool caretVisible READ caretVisible NOTIFY caretVisibleChanged)

public:
    explicit EditorItem(QQuickItem *parent = nullptr);

    TextDocument *document() const { return m_document; }
    void setDocument(TextDocument *document);

    QColor backgroundColor() const { return m_backgroundColor; }
    QColor foregroundColor() const { return m_foregroundColor; }
    QColor lineNumberColor() const { return m_lineNumberColor; }
    bool previewEnabled() const { return m_previewEnabled; }
    void setLineNumberColor(const QColor &color);
    void setPreviewEnabled(bool enabled);
    bool lineNumbersVisible() const { return m_lineNumbersVisible; }
    void setLineNumbersVisible(bool visible);
    QColor selectionColor() const { return m_selectionColor; }
    QColor caretColor() const { return m_caretColor; }
    QColor currentLineColor() const { return m_currentLineColor; }
    QColor matchColor() const { return m_matchColor; }
    QColor currentMatchColor() const { return m_currentMatchColor; }
    void setBackgroundColor(const QColor &color);
    void setForegroundColor(const QColor &color);
    void setSelectionColor(const QColor &color);
    void setCaretColor(const QColor &color);
    void setCurrentLineColor(const QColor &color);
    void setMatchColor(const QColor &color);
    void setCurrentMatchColor(const QColor &color);

    QString languageId() const { return m_languageIdName; }
    void setLanguageId(const QString &id);
    void setLanguage(LanguageId language);
    bool largeFileHighlightingEnabled() const { return m_largeFileHighlightingEnabled; }
    void setLargeFileHighlightingEnabled(bool enabled);
    QString frontmatterLabel() const { return m_frontmatterLabel; }
    void setFrontmatterLabel(const QString &label);
    QVariantMap syntaxColors() const;
    void setSyntaxColors(const QVariantMap &colors);
    QVariantMap paletteColors() const;
    void setPaletteColors(const QVariantMap &colors);
    NoteIndex *notes() const { return m_notes; }
    void setNotes(NoteIndex *notes);
    ImageUtils::ImageCache *imageCache() const { return m_imageCache; }
    void setImageCache(ImageUtils::ImageCache *cache);
    QObject *imageCacheObject() const { return m_imageCache; }
    void setImageCacheObject(QObject *cache);
    QVariantMap imageLabels() const { return m_imageLabels; }
    void setImageLabels(const QVariantMap &labels);
    bool completionActive() const { return m_completionActive; }

    SearchController *search() const { return m_search; }
    void setSearch(SearchController *search);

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
    int selectionCharacters() const;
    QRectF caretRect() const;
    bool caretVisible() const;

    Q_INVOKABLE void focusEditor();
    Q_INVOKABLE void ensureCursorVisible();
    Q_INVOKABLE void revealRange(qint64 start, qint64 length, bool focusEditor);
    Q_INVOKABLE QString selectedText() const;
    Q_INVOKABLE void goToLine(int line);
    Q_INVOKABLE void insertTextAtCursor(const QString &text);
    Q_INVOKABLE void insertTextAtPosition(qreal x, qreal y, const QString &text);
    Q_INVOKABLE void applyWikiCompletion(const QString &text);
    Q_INVOKABLE void cancelCompletion();
    Q_INVOKABLE int contextImageWidth() const;
    Q_INVOKABLE int contextImageHeight() const;
    Q_INVOKABLE QString contextImageTarget() const;
    Q_INVOKABLE bool contextImageIsWiki() const;
    Q_INVOKABLE bool contextImageHasError() const;
    Q_INVOKABLE bool contextImageCanFix() const;
    Q_INVOKABLE int contextImageLine() const;
    Q_INVOKABLE int contextImageColumn() const;
    Q_INVOKABLE int contextImageLength() const;
    Q_INVOKABLE QString contextImageLinkText() const;
    Q_INVOKABLE QString contextImageAlt() const;
    Q_INVOKABLE void replaceContextImageTarget(const QString &newTarget);
    Q_INVOKABLE void applyContextImageSize(int width, int height);
    Q_INVOKABLE QVariantMap tableContextAt(qreal x, qreal y);
    Q_INVOKABLE bool createTable(int columns, int rows);
    Q_INVOKABLE bool insertTableRowAbove(int line, int column);
    Q_INVOKABLE bool insertTableRowBelow(int line, int column);
    Q_INVOKABLE bool deleteTableRow(int line, int column);
    Q_INVOKABLE bool insertTableColumnLeft(int line, int column);
    Q_INVOKABLE bool insertTableColumnRight(int line, int column);
    Q_INVOKABLE bool deleteTableColumn(int line, int column);
    Q_INVOKABLE bool formatTable(int line, int column);
    Q_INVOKABLE bool deleteTable(int line, int column);

    void paint(QPainter *painter) override;

signals:
    void documentChanged();
    void colorsChanged();
    void languageChanged();
    void largeFileHighlightingChanged();
    void frontmatterLabelChanged();
    void syntaxColorsChanged();
    void searchChanged();
    void fontChanged();
    void previewEnabledChanged();
    void lineNumbersVisibleChanged();
    void notesChanged();
    void imageCacheChanged();
    void imageLabelsChanged();
    void completionChanged();
    void clipboardImagePasteRequested();
    void imageFilesPasted(const QStringList &paths);
    void imageFilesDropped(const QStringList &paths);
    void imageBytesDropped(const QString &base64, const QString &fileName,
                           const QString &extension);
    void brokenImageFindRequested();
    void brokenImageFixRequested();
    void noteLinkActivated(const QString &target);
    void completionRequested(const QString &notePart, const QString &headingPart,
                             bool headingMode, const QRectF &cursorRect);
    void completionDismissed();
    void completionNavigate(int delta);
    void completionAccept();
    void contextMenuRequested(qreal x, qreal y);
    void scrollChanged();
    void layoutChanged();
    void cursorChanged();
    void caretRectChanged();
    void caretVisibleChanged();
    void saveRequested();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    qreal lineHeight() const { return m_lineHeight; }
    qreal leftPadding() const;
    qreal topPadding() const { return 16.0; }
    qreal rightPadding() const;
    qreal gutterWidth() const;
    qreal textLeft() const { return gutterWidth() + leftPadding(); }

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
    bool rawLineWraps() const;
    QVector<QPair<int, int>> wrapDisplayRows(const QString &display, qreal available) const;
    QVector<QPair<int, int>> rawRowsForLine(int lineIndex) const;
    int sourceColumnForDisplayColumn(const QString &line, int displayCol) const;
    qint64 previousCharacter(qint64 pos) const;
    qint64 nextCharacter(qint64 pos) const;
    qint64 wordLeft(qint64 pos) const;
    qint64 wordRight(qint64 pos) const;
    QPointF cursorPoint() const;
    void selectWordAt(qint64 pos);
    QColor colorForToken(int kind) const;
    void drawLine(QPainter *painter, int line, qint64 selStart, qint64 selEnd);

    bool previewActive() const;
    bool markdownUsable() const;
    bool tableEditingAvailable() const;
    QStringList documentLines() const;
    bool findTableAtLineFast(int line, MarkdownTable *table, int *logicalRow = nullptr,
                             bool *isSeparator = nullptr) const;
    bool fillTableContext(int line, int column, QVariantMap *out) const;
    bool resolveTableCommand(int line, int column, MarkdownTable *table, int *logicalRow,
                             bool *isSeparator, int *clampedColumn) const;
    bool applyTableLinesEdit(int startLine, int endLine, const QStringList &newLines,
                             int targetLineOffset, int targetColumn);
    bool handleTableNavigation(int key, bool shift);
    int tableDeletionAction(bool backward) const;
    bool tableCellAtPoint(const QPointF &point, int tableStartLine, int *row, int *column) const;
    bool resolveTableSelection(MarkdownTable *table, int *minRow, int *maxRow,
                               int *minCol, int *maxCol, bool *wholeTable) const;
    void clearTableSelection();
    bool insertTableBlock(const QStringList &tableLines);
    bool copyTableSelection() const;
    bool cutTableSelection();
    bool deleteTableSelection();
    bool pasteTableSelection();
    void updateMarkdownPreviewState();
    bool lineRenderedNow(int line, const QSet<int> &activeBlocks) const;
    const QSet<int> &activeMarkdownBlocks() const;
    QFont markdownFont(const MarkdownRun &run, int headingLevel, bool forceBold = false) const;
    QColor markdownColor(const MarkdownRun &run, int headingLevel) const;
    QColor paletteRole(const QString &key, const QColor &fallback) const;
    QColor previewRoleColor(int role) const;
    qreal markdownCharWidth() const;
    void invalidateLineLayout() const;
    void invalidateLineLayoutHeightsOnly() const;
    void invalidateLineLayoutFromLine(int firstLine) const;
    void invalidateLineLayoutIfActiveChanged() const;
    void ensureLineLayout() const;
    qreal lineTopOffset(int lineIndex) const;
    qreal lineHeightAt(int lineIndex) const;
    qreal lineY(int lineIndex) const;
    int lineAtContentY(qreal contentY) const;
    qreal markdownLineVisualHeight(int lineIndex, const MarkdownLine &line,
                                   const MarkdownBlock &block) const;
    qreal markdownBaseRowHeight(int lineIndex, const MarkdownLine &line,
                                const MarkdownBlock &block) const;
    bool markdownBlockWraps(const MarkdownBlock &block) const;
    qreal frontmatterLineHeight(int lineIndex, const MarkdownBlock &block) const;
    QVector<qreal> markdownTableColumnWidths(const MarkdownBlock &block) const;
    QPointF markdownTableCursorPoint(int lineIndex, const MarkdownBlock &block,
                                     const MarkdownLine &line, int sourceColumn) const;
    qreal markdownTableRowHeightForLine(int lineIndex, const MarkdownLine &line,
                                        const MarkdownBlock &block) const;
    struct MarkdownRunLayout {
        int runIndex = -1;
        qreal x = 0.0;
        qreal width = 0.0;
        QFont font;
        QString text;
        int sourceStart = -1;
        int sourceEnd = -1;
        bool embed = false;
        QString embedTarget;
        QString embedExcerpt;
        qreal embedTargetWidth = 0.0;
        qreal embedExcerptWidth = 0.0;
        bool image = false;
        QImage imageData;
        QSize naturalSize;
        QString imageErrorKey;
        QString imageErrorDetail;
        QString imageTarget;
        bool imageWiki = false;
        bool imageBroken = false;
        bool imageCanFind = false;
        bool imageCanFix = false;
        bool imageLoading = false;
        bool imageInvalid = false;
        qreal imageWidth = 0.0;
        qreal imageHeight = 0.0;
        int requestedWidth = 0;
        int requestedHeight = 0;
    };
    struct MarkdownRowLayout {
        QVector<MarkdownRunLayout> layouts;
        qreal width = 0.0;
        qreal height = 0.0;
    };
    struct CachedPaintRows {
        qreal viewWidth = -1.0;
        qreal startX = -1.0;
        bool requestImages = false;
        qreal totalHeight = 0.0;
        QVector<MarkdownRowLayout> rows;
        QVector<qreal> heights;
    };
    struct CachedRawRows {
        qreal available = -1.0;
        QVector<QPair<int, int>> rows;
    };
    struct ContextImage {
        bool valid = false;
        int line = -1;
        int sourceStart = -1;
        int sourceLength = 0;
        MarkdownImageKind kind = MarkdownImageKind::None;
        QString target;
        QString linkText;
        QString alt;
        int width = 0;
        int height = 0;
        bool error = false;
        bool canResize = false;
        bool canFix = false;
        bool wiki = false;
    };
    struct ResizeState {
        bool active = false;
        int line = -1;
        int sourceStart = -1;
        int sourceLength = 0;
        MarkdownImageKind kind = MarkdownImageKind::None;
        QString linkText;
        qreal startMouseX = 0.0;
        qreal startWidth = 0.0;
        qreal startHeight = 0.0;
        int width = 0;
        int height = 0;
    };
    QVector<MarkdownRunLayout> layoutMarkdownRuns(const MarkdownLine &line, int lineIndex,
                                                  qreal startX, bool forceBold = false,
                                                  bool requestImages = false) const;
    QVector<MarkdownRowLayout> layoutMarkdownRows(const MarkdownLine &line, int lineIndex,
                                                  qreal startX, qreal availableWidth,
                                                  bool forceBold = false,
                                                  bool requestImages = false) const;
    void paintMarkdownRuns(QPainter *painter, int lineIndex, const MarkdownLine &line,
                           const QVector<MarkdownRun> &runs,
                           const QVector<MarkdownRunLayout> &layouts,
                           qreal y, qreal rowHeight, bool forceBold = false) const;
    void drawMarkdownLine(QPainter *painter, int lineIndex, qreal y,
                          const QSet<int> &activeBlocks) const;
    void drawFrontmatterLine(QPainter *painter, int lineIndex, const MarkdownBlock &block,
                             qreal y) const;
    void drawMarkdownTable(QPainter *painter, int lineIndex, const MarkdownLine &line,
                           const MarkdownBlock &block, qreal y) const;
    void drawCheckbox(QPainter *painter, qreal x, qreal y, qreal rowHeight, bool checked) const;
    qint64 renderedPositionAt(int lineIndex, const QPointF &point) const;
    bool markdownInteractiveAt(const QPointF &point) const;
    bool tryOpenMarkdownLink(int lineIndex, const QPointF &point);
    bool tryOpenRawNoteLink(int lineIndex, const QPointF &point);
    bool tryToggleMarkdownTask(int lineIndex, const QPointF &point);
    void updateCompletion();
    MarkdownRunLayout layoutImageRun(const MarkdownRun &run, int lineIndex, qreal maxWidth,
                                     bool requestImages) const;
    bool imageHitAt(const QPointF &point, ContextImage *context, bool *onHandle,
                    QString *action) const;
    void drawImageLayout(QPainter *painter, const MarkdownRunLayout &layout,
                         qreal x, qreal y, qreal rowHeight, int lineIndex) const;
    QVector<qreal> markdownRowHeights(int lineIndex,
                                      const QVector<MarkdownRowLayout> &rows) const;
    int markdownRowIndexAt(int lineIndex, const QVector<MarkdownRowLayout> &rows,
                           qreal localY, qreal *rowTop = nullptr,
                           qreal *rowHeight = nullptr) const;
    void clearHoveredImage();
    void finishImageResize();
    QString resizedImageLink(const QString &link, MarkdownImageKind kind,
                             int width, int height) const;
    QString rebuiltImageLink(const ContextImage &context, const QString &newTarget) const;
    void replaceDocumentRange(int line, int column, int length, const QString &text);

    mutable bool m_lineLayoutDirty = true;
    mutable int m_lineLayoutCount = -1;
    mutable QVector<qreal> m_lineTops;
    mutable QVector<qreal> m_lineHeights;
    mutable QHash<int, CachedPaintRows> m_paintRowCache;
    mutable QHash<int, CachedRawRows> m_rawRowCache;
    mutable QHash<int, QVector<qreal>> m_tableWidthCache;
    mutable bool m_activeBlocksValid = false;
    mutable qint64 m_activeBlocksCursor = -1;
    mutable qint64 m_activeBlocksAnchor = -1;
    mutable QSet<int> m_activeBlocksCache;
    mutable QSet<int> m_lineLayoutActiveBlocks;
    mutable bool m_lineLayoutHadPreview = false;
    mutable int m_lineLayoutDirtyFrom = 0;
    qint64 m_pendingInvalidatedOffset = -1;
    QPointer<TextDocument> m_document;
    QPointer<SearchController> m_search;
    Highlighter *m_highlighter = nullptr;
    MarkdownPreview *m_markdownPreview = nullptr;
    NoteIndex *m_notes = nullptr;
    ImageUtils::ImageCache *m_imageCache = nullptr;
    QVariantMap m_imageLabels;
    mutable ContextImage m_contextImage;
    ResizeState m_resize;
    int m_hoverImageLine = -1;
    int m_hoverImageSourceStart = -1;
    QHash<QString, QColor> m_paletteColors;
    QVariantMap m_paletteColorsMap;
    bool m_completionActive = false;
    bool m_completionSuppressed = false;
    bool m_suppressCompletionUpdate = false;
    bool m_suppressAutoEnsure = false;
    qint64 m_completionStart = 0;
    QString m_completionNote;
    bool m_completionHeadingMode = false;
    QColor m_backgroundColor{QStringLiteral("#16161A")};
    QColor m_foregroundColor{QStringLiteral("#C8C8D0")};
    QColor m_lineNumberColor{QStringLiteral("#8E8E9A")};
    bool m_previewEnabled = false;
    bool m_lineNumbersVisible = true;
    QColor m_selectionColor{QStringLiteral("#343441")};
    QColor m_caretColor{QStringLiteral("#FFD60A")};
    QColor m_currentLineColor{QStringLiteral("#1D1D24")};
    QColor m_matchColor{QStringLiteral("#55E0AF68")};
    QColor m_currentMatchColor{QStringLiteral("#CCFFD60A")};
    LanguageId m_languageId = LanguageId::Plain;
    QString m_languageIdName = QStringLiteral("plain");
    bool m_largeFileHighlightingEnabled = false;
    QString m_frontmatterLabel = QStringLiteral("Properties");
    QHash<QString, QColor> m_syntaxColors;
    QVariantMap m_syntaxColorsMap;

    QFont m_font;
    QString m_fontFamily;
    int m_fontPixelSize = 15;
    qreal m_lineHeight = 24.0;
    qreal m_ascent = 15.0;
    qreal m_markdownCharWidth = 8.0;
    qreal m_headingHeights[7] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};

    qint64 m_cursor = 0;
    qint64 m_anchor = 0;
    qreal m_scrollY = 0.0;
    qreal m_xOffset = 0.0;
    QString m_preedit;
    QTimer m_blinkTimer;
    bool m_caretVisible = true;
    bool m_dragging = false;
    bool m_tableDragActive = false;
    int m_tableDragStartLine = -1;
    int m_tableDragEndLine = -1;
    int m_tableDragAnchorRow = 0;
    int m_tableDragAnchorCol = 0;
    QPointF m_tableDragStartPoint;
    bool m_tableSelectionActive = false;
    int m_tableSelectionStartLine = -1;
    int m_tableSelectionEndLine = -1;
    int m_tableSelectionAnchorRow = 0;
    int m_tableSelectionAnchorCol = 0;
    int m_tableSelectionFocusRow = 0;
    int m_tableSelectionFocusCol = 0;
};
