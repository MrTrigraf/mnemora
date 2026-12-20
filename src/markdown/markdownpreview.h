#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <memory>

class TextDocument;

enum class MarkdownBlockKind {
    Frontmatter,
    Heading,
    Paragraph,
    CodeBlock,
    BlockQuote,
    Callout,
    ListItem,
    Table,
    HtmlBlock,
    ThematicBreak
};

enum MarkdownStyleFlag : quint32 {
    MdStyleBold = 1u << 0,
    MdStyleItalic = 1u << 1,
    MdStyleStrike = 1u << 2,
    MdStyleUnderline = 1u << 3,
    MdStyleCode = 1u << 4,
    MdStyleLink = 1u << 5,
    MdStyleImage = 1u << 6,
    MdStyleTag = 1u << 7,
    MdStyleWiki = 1u << 8,
    MdStyleEmbed = 1u << 9,
    MdStyleMark = 1u << 10,
    MdStyleSub = 1u << 11,
    MdStyleSup = 1u << 12,
    MdStyleMuted = 1u << 13,
    MdStyleCalloutTitle = 1u << 14
};

enum class MarkdownImageKind {
    None,
    Markdown,
    Wiki,
    DataUri
};

enum MarkdownColorRole {
    MdColorDefault = 0,
    MdColorSecondary,
    MdColorAccent,
    MdColorRed,
    MdColorYellow,
    MdColorOrange,
    MdColorGreen,
    MdColorCyan,
    MdColorBlue,
    MdColorMagenta,
    MdColorBright
};

struct MarkdownRun {
    QString text;
    int sourceStart = -1;
    int sourceEnd = -1;
    quint32 style = 0;
    int color = MdColorDefault;
    int tokenKind = 0;
    QString url;
    QColor customColor;
    QColor background;
    MarkdownImageKind imageKind = MarkdownImageKind::None;
    QString imageTarget;
    QString imageMime;
    QString imageTitle;
    int imageWidth = 0;
    int imageHeight = 0;
    int imageDataColumn = -1;
    int imageDataLength = 0;
    quint64 imageDataHash = 0;
    QString imageError;
};

struct MarkdownLine {
    QVector<MarkdownRun> runs;
    int blockIndex = -1;
    int indentChars = 0;
    int headingLevel = 0;
    bool horizontalRule = false;
    bool task = false;
    bool taskChecked = false;
    int checkboxColumn = -1;
    bool tableHeader = false;
    bool tableSeparator = false;
    QVector<QVector<MarkdownRun>> tableCells;
    int align = 0;
};

struct MarkdownProperty {
    QString key;
    QString value;
    QStringList listValues;
    QVector<int> itemLines;
    int keyLine = -1;
    bool isList = false;
};

struct MarkdownBlock {
    MarkdownBlockKind kind = MarkdownBlockKind::Paragraph;
    int startLine = 0;
    int endLine = 0;
    int headingLevel = 0;
    QString codeLanguage;
    bool codeFenced = false;
    int codeStartLine = 0;
    int codeEndLine = 0;
    QString calloutType;
    QString calloutTitle;
    int calloutColor = MdColorBlue;
    int quoteDepth = 0;
    QVector<int> tableAligns;
    QVector<int> tableWidths;
    int listDepth = 0;
    bool listOrdered = false;
    int listNumber = 0;
    bool alwaysRaw = false;
    QVector<MarkdownProperty> frontmatterProperties;
};

class MarkdownPreview : public QObject {
    Q_OBJECT

public:
    explicit MarkdownPreview(QObject *parent = nullptr);
    ~MarkdownPreview() override;

    void setDocument(TextDocument *document);
    void setActive(bool active);
    bool active() const { return m_active; }
    bool hasData() const { return m_parsed; }

    int lineCount() const { return m_lines.size(); }
    const MarkdownLine &line(int index) const;
    int blockCount() const { return m_blocks.size(); }
    const MarkdownBlock &block(int index) const;
    int blockForLine(int line) const;

    QSet<int> activeBlocks(int cursorLine, int selectionMinLine, int selectionMaxLine,
                           bool hasSelection) const;
    int taskToggleColumn(int line, bool *checked) const;

    void parse();
    void ensureParsed();

signals:
    void changed();

private:
    struct AsyncResult;
    bool largeDocument() const;
    void scheduleAsyncParse(int delayMs);
    void startAsyncParse();
    void applyAsyncResult(int generation, std::shared_ptr<AsyncResult> result);
    void markDirty();

    QPointer<TextDocument> m_document;
    bool m_active = false;
    bool m_parsed = false;
    bool m_dirty = false;
    bool m_asyncRunning = false;
    bool m_asyncPending = false;
    int m_generation = 0;
    QTimer m_asyncTimer;
    QVector<MarkdownLine> m_lines;
    QVector<MarkdownBlock> m_blocks;
    QVector<int> m_lineBlock;
    static const MarkdownLine s_emptyLine;
    static const MarkdownBlock s_emptyBlock;
};
