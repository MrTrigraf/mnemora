#include "appcontroller.h"
#include "editoritem.h"
#include "encoding.h"
#include "fileio.h"
#include "gitservice.h"
#include "highlighter.h"
#include "imagecache.h"
#include "imageutils.h"
#include "imagevieweritem.h"
#include "language.h"
#include "lexer.h"
#include "literalsearch.h"
#include "markdownpreview.h"
#include "markdowntable.h"
#include "noteindex.h"
#include "piecetable.h"
#include "searchcontroller.h"
#include "settings.h"
#include "textdocument.h"
#include "theme.h"
#include "translator.h"
#include "vaultcontroller.h"
#include "vaulttreemodel.h"
#include "vaultutils.h"

#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QDropEvent>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QImageReader>
#include <QInputMethodEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QPainter>
#include <QKeyEvent>
#include <QLocalServer>
#include <QLocalSocket>
#include <QHostAddress>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest>
#include <cmath>
#include <functional>
#include <memory>
#include <qqml.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool writeTextFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

QByteArray externalThemeJson(const QString &accent, const QString &name = QStringLiteral("test-theme"))
{
    return QStringLiteral(
               "{\n"
               "  \"version\": 1,\n"
               "  \"name\": \"%1\",\n"
               "  \"palette\": {\n"
               "    \"background\": \"#101010\",\n"
               "    \"foreground\": \"#F0F0F0\",\n"
               "    \"accent\": \"%2\",\n"
               "    \"green\": \"#00FF00\"\n"
               "  },\n"
               "  \"syntax\": { \"keyword\": \"#123456\" }\n"
               "}\n")
        .arg(name, accent)
        .toUtf8();
}

QByteArray makeImageBytes(const QByteArray &format, int width = 16, int height = 12,
                          const QColor &color = QColor(Qt::red))
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    QByteArray out;
    QBuffer buffer(&out);
    if (!buffer.open(QIODevice::WriteOnly))
        return {};
    if (!image.save(&buffer, format.constData()))
        return {};
    return out;
}

QByteArray tinyGifBytes()
{
    return QByteArray("GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff"
                      "!\xf9\x04\x01\x00\x00\x00\x00,\x00\x00\x00\x00\x01\x00\x01\x00"
                      "\x00\x02\x02D\x01\x00;", 43);
}

QByteArray simpleTgaBytes()
{
    QByteArray bytes(18 + 2 * 2 * 3 + 26, '\0');
    bytes[2] = 2; // uncompressed true-color
    bytes[12] = 2;
    bytes[13] = 0;
    bytes[14] = 2;
    bytes[15] = 0;
    bytes[16] = 24;
    bytes[17] = 0x20; // top-left origin
    for (int i = 0; i < 2 * 2; ++i) {
        bytes[18 + i * 3 + 0] = static_cast<char>(0x20);
        bytes[18 + i * 3 + 1] = static_cast<char>(0x40);
        bytes[18 + i * 3 + 2] = static_cast<char>(0x80);
    }
    const QByteArray footer("TRUEVISION-XFILE");
    bytes.replace(18 + 12 + 8, footer.size(), footer);
    return bytes;
}

QByteArray hugeJpegHeader()
{
    QByteArray bytes = makeImageBytes("JPG", 16, 16);
    for (int i = 0; i + 10 < bytes.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(bytes[i]);
        const unsigned char b = static_cast<unsigned char>(bytes[i + 1]);
        if (a == 0xFF && (b == 0xC0 || b == 0xC2)) {
            bytes[i + 5] = static_cast<char>(20000 >> 8);
            bytes[i + 6] = static_cast<char>(20000 & 255);
            bytes[i + 7] = static_cast<char>(20000 >> 8);
            bytes[i + 8] = static_cast<char>(20000 & 255);
            break;
        }
    }
    return bytes;
}

QByteArray readBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool writeBytes(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

void verifyLineIndex(const PieceTable &table)
{
    const QString text = table.toText();
    QVector<qint64> expectedStarts{0};
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\n'))
            expectedStarts.append(i + 1);
    }
    QCOMPARE(table.lineCount(), expectedStarts.size());
    for (int line = 0; line < expectedStarts.size(); ++line) {
        QCOMPARE(table.lineStart(line), expectedStarts.at(line));
        const qint64 expectedEnd = line + 1 < expectedStarts.size() ? expectedStarts.at(line + 1) - 1
                                                                    : text.size();
        QCOMPARE(table.lineEnd(line), expectedEnd);
        QCOMPARE(table.lineText(line), text.mid(expectedStarts.at(line), expectedEnd - expectedStarts.at(line)));
    }
}

bool hasTokenKind(const QVector<Token> &tokens, TokenKind kind)
{
    for (const Token &token : tokens) {
        if (token.kind == kind)
            return true;
    }
    return false;
}

int tokenCount(const QVector<Token> &tokens, TokenKind kind)
{
    int count = 0;
    for (const Token &token : tokens) {
        if (token.kind == kind)
            ++count;
    }
    return count;
}

QString tokenTexts(const QString &line, const QVector<Token> &tokens, TokenKind kind)
{
    QStringList parts;
    for (const Token &token : tokens) {
        if (token.kind == kind)
            parts.append(line.mid(token.start, token.length));
    }
    return parts.join(QLatin1Char('|'));
}

QVector<Token> lexSingle(LanguageId language, const QString &line, LexerState *state = nullptr)
{
    QVector<Token> tokens;
    LexerState in = state ? *state : LexerState{};
    LexerState out = lexLine(language, line, in, &tokens);
    if (state)
        *state = out;
    return tokens;
}

bool runGitCommand(const QString &dir, const QStringList &args, QByteArray *out = nullptr)
{
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    env.insert(QStringLiteral("GIT_CONFIG_GLOBAL"), QStringLiteral("/dev/null"));
    env.insert(QStringLiteral("GIT_CONFIG_SYSTEM"), QStringLiteral("/dev/null"));
    process.setProcessEnvironment(env);
    process.setWorkingDirectory(dir);
    process.start(QStringLiteral("git"), args);
    if (!process.waitForStarted(5000))
        return false;
    if (!process.waitForFinished(15000))
        return false;
    if (out)
        *out = process.readAllStandardOutput();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QByteArray err = process.readAllStandardError();
        if (!err.isEmpty())
            qWarning().noquote() << "git" << args.join(QLatin1Char(' ')) << ":" << QString::fromUtf8(err);
        return false;
    }
    return true;
}

bool initGitRepo(const QString &path)
{
    if (!QDir().mkpath(path))
        return false;
    return runGitCommand(path, {QStringLiteral("init"), QStringLiteral("-b"), QStringLiteral("main")})
           && runGitCommand(path, {QStringLiteral("config"), QStringLiteral("user.name"),
                                   QStringLiteral("Test User")})
           && runGitCommand(path, {QStringLiteral("config"), QStringLiteral("user.email"),
                                   QStringLiteral("test@example.com")})
           && runGitCommand(path, {QStringLiteral("config"), QStringLiteral("commit.gpgsign"),
                                   QStringLiteral("false")});
}

bool commitGitAll(const QString &path, const QString &message)
{
    return runGitCommand(path, {QStringLiteral("add"), QStringLiteral("-A")})
           && runGitCommand(path, {QStringLiteral("commit"), QStringLiteral("-m"), message});
}

bool writeExecutableScript(const QString &path, const QByteArray &script)
{
    if (!writeTextFile(path, script))
        return false;
    return QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner | QFileDevice::ReadGroup
                                           | QFileDevice::ExeGroup | QFileDevice::ReadOther
                                           | QFileDevice::ExeOther);
}

class GitDaemon {
public:
    ~GitDaemon() { stop(); }

    bool start(const QString &basePath)
    {
        QTcpServer probe;
        if (!probe.listen(QHostAddress::LocalHost, 0))
            return false;
        m_port = probe.serverPort();
        probe.close();
        m_process.setProcessEnvironment(QProcessEnvironment::systemEnvironment());
        m_process.start(QStringLiteral("git"),
                        {QStringLiteral("daemon"),
                         QStringLiteral("--reuseaddr"),
                         QStringLiteral("--export-all"),
                         QStringLiteral("--enable=receive-pack"),
                         QStringLiteral("--base-path=") + basePath,
                         QStringLiteral("--listen=127.0.0.1"),
                         QStringLiteral("--port=") + QString::number(m_port),
                         basePath});
        if (!m_process.waitForStarted(5000))
            return false;
        for (int i = 0; i < 40; ++i) {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(m_port));
            if (socket.waitForConnected(100)) {
                socket.disconnectFromHost();
                return true;
            }
            QThread::msleep(50);
        }
        stop();
        return false;
    }

    QString url(const QString &repoName) const
    {
        return QStringLiteral("git://127.0.0.1:%1/%2").arg(m_port).arg(repoName);
    }

    void stop()
    {
        if (m_process.state() != QProcess::NotRunning) {
            m_process.terminate();
            if (!m_process.waitForFinished(2000)) {
                m_process.kill();
                m_process.waitForFinished(1000);
            }
        }
    }

private:
    QProcess m_process;
    int m_port = 0;
};

class BasicAuthHttpServer {
public:
    BasicAuthHttpServer()
    {
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this] {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                auto done = std::make_shared<bool>(false);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer, done] {
                    if (*done)
                        return;
                    buffer->append(socket->readAll());
                    if (!buffer->contains("\r\n\r\n"))
                        return;
                    *done = true;
                    ++requests;
                    QByteArray authorization;
                    const QList<QByteArray> lines = buffer->split('\n');
                    for (const QByteArray &line : lines) {
                        if (line.toLower().startsWith("authorization:"))
                            authorization = line.mid(line.indexOf(':') + 1).trimmed();
                    }
                    if (authorization.isEmpty()) {
                        socket->write("HTTP/1.1 401 Unauthorized\r\n"
                                      "WWW-Authenticate: Basic realm=\"test\"\r\n"
                                      "Content-Length: 0\r\nConnection: close\r\n\r\n");
                    } else {
                        lastAuthorization = authorization;
                        socket->write("HTTP/1.1 404 Not Found\r\n"
                                      "Content-Length: 0\r\nConnection: close\r\n\r\n");
                    }
                    socket->flush();
                    socket->disconnectFromHost();
                });
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    bool start()
    {
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString url(const QString &repoName) const
    {
        return QStringLiteral("http://127.0.0.1:%1/%2")
            .arg(m_server.serverPort())
            .arg(repoName);
    }

    int requests = 0;
    QByteArray lastAuthorization;
    QTcpServer m_server;
};

} // namespace

class TestMnemora : public QObject {
    Q_OBJECT

private slots:
    void defaultThemeLoads();
    void externalThemeOverridesAndDerives();
    void invalidThemeFallsBack();
    void brokenSymlinkFallsBack();
    void themeReloadsOnFileChange();
    void themeSymlinkRetargets();
    void translatorCatalogsMatch();
    void fileBrowserNavigatesAndCreatesFolder();
    void settingsRecentFoldersPersist();
    void controllerSelectionsAndErrors();
    void translatorFollowsLocale();
    void cliHeadlessCommands();
    void pieceTableEditsAndLineIndex();
    void encodingRoundTrip();
    void encodingErrorsAndDetection();
    void documentPreservesBytesEncodingAndEol();
    void documentMixedLineEndingsRequireConfirmation();
    void documentExternalConflictAndForceSave();
    void documentLegacyEncodingManualOpen();
    void documentSymlinkAndHardlinkSave();
    void documentUndoRedoAndModifiedState();
    void controllerEncodingChoiceAndSave();
    void documentWatchesExternalChanges();
    void editorItemInputUndoSelectionAndIme();
    void languageRegistryDetectsAll();
    void lexersProduceRepresentativeTokens();
    void highlighterMultilineStateAndInvalidation();
    void highlighterLargeFileAndLongLine();
    void documentEditGroupsUndoRedoCancel();
    void literalSearchAndLineMatches();
    void searchControllerNavigationAndReplace();
    void searchControllerReplaceAllUndoRedo();
    void searchControllerCancelReplaceAllRun();
    void searchControllerAsyncScanAndCancel();
    void appControllerDocumentFacts();
    void editorItemRevealSelectionAndCharacters();
    void editorWrappedCursorRowAtHalfWidth();
    void settingsGeometryPersist();
    void vaultTreeFilteringAndExpanding();
    void vaultOperationsAndConflicts();
    void vaultImportAndFolderChoices();
    void vaultRenameMoveUpdatesOpenDocument();
    void vaultWatcherAndDeleteBehavior();
    void markdownPreviewGfmAndExtensions();
    void markdownPreviewSafetyAndFrontmatter();
    void markdownPreviewEditorAndModes();
    void markdownPreviewPaintAndAsync();
    void markdownTableModelAndFormatting();
    void editorTableOperationsAndUndo();
    void editorTableNavigationAndContext();
    void noteIndexWikiLinksBacklinksTags();
    void noteIndexSearchQuickSwitchIconsTemplates();
    void noteIndexLinkRewrites();
    void appControllerNoteLinksTemplatesAndIcons();
    void editorItemWikiCompletionAndLinks();
    void gitServiceStatusDiffStageCommit();
    void gitServicePushPullAndUpstream();
    void gitServicePullConflictAbortAndResolve();
    void gitServiceNoRepositoryAndSubfolderVault();
    void gitExecutionHardening();
    void gitScopeAndPathValidation();
    void gitWorktreeConfigSigningAndProxyHardening();
    void gitPathspecWorktreeAndPullScope();
    void gitAttributesIndexAndLimits();
    void vaultSymlinkComponentsNoFollow();
    void gitAskpassHelperProtocol();
    void gitServiceAskpassDialogAndCache();
    void askpassSocketHardening();
    void vaultSymlinkEscapesBlocked();
    void fileIoFifoSymlinkAndLimits();
    void markdownHtmlNestingLimit();
    void qmlPlainTextAndNoNetwork();
    void gitQmlOverlaysSmoke();
    void imageFormatsLimitsAndSvg();
    void imageDataUriAndParser();
    void imageIndexResolutionAndLinks();
    void imageVaultSaveAndSymlinks();
    void imageLinkRewrites();
    void imageCacheAsyncAndLru();
    void imageSingleFileAndMigration();
    void imageEditorPaintResizeAndBroken();
    void imageDisplayAndInputRegression();
};

void TestMnemora::defaultThemeLoads()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    Theme theme(dir.filePath(QStringLiteral("missing/theme.json")));
    QVERIFY(theme.usingFallback());
    QVERIFY(theme.warning().isEmpty());
    QCOMPARE(theme.name(), QStringLiteral("mnemora-default"));
    QCOMPARE(theme.background(), QColor(QStringLiteral("#16161A")));
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FFD60A")));
    QVERIFY(!theme.light());
    QVERIFY(theme.role(QStringLiteral("syntax.keyword")).isValid());
    QCOMPARE(theme.added(), theme.green());
}

void TestMnemora::externalThemeOverridesAndDerives()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString themePath = dir.filePath(QStringLiteral("theme.json"));
    QVERIFY(writeTextFile(themePath, externalThemeJson(QStringLiteral("#FF0000"))));

    Theme theme(themePath);
    QVERIFY(!theme.usingFallback());
    QVERIFY(theme.warning().isEmpty());
    QCOMPARE(theme.name(), QStringLiteral("test-theme"));
    QCOMPARE(theme.background(), QColor(QStringLiteral("#101010")));
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FF0000")));
    QCOMPARE(theme.accentForeground(), QColor(Qt::black));
    QCOMPARE(theme.role(QStringLiteral("syntax.keyword")), QColor(QStringLiteral("#123456")));
    QCOMPARE(theme.role(QStringLiteral("git.added")), QColor(QStringLiteral("#00FF00")));
    QVERIFY(theme.surface() != QColor(QStringLiteral("#1D1D24")));
    QVERIFY(theme.source().endsWith(QStringLiteral("theme.json")));
}

void TestMnemora::invalidThemeFallsBack()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString themePath = dir.filePath(QStringLiteral("theme.json"));
    QVERIFY(writeTextFile(themePath, "{\"version\": 2, \"palette\": {\"background\": \"#000000\"}}"));

    Theme theme(themePath);
    QVERIFY(theme.usingFallback());
    QVERIFY(theme.warning().contains(QStringLiteral("Unsupported theme schema version")));
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FFD60A")));

    QVERIFY(writeTextFile(themePath, "{\"version\": 1, \"palette\": {\"unknown\": \"#000000\"}}"));
    theme.reload();
    QVERIFY(theme.usingFallback());
    QVERIFY(theme.warning().contains(QStringLiteral("Unknown palette key")));

    QVERIFY(writeTextFile(themePath, "{\"version\": 1, \"palette\": {\"background\": \"#GGGGGG\"}}"));
    theme.reload();
    QVERIFY(theme.usingFallback());
    QVERIFY(theme.warning().contains(QStringLiteral("Invalid color")));
}

void TestMnemora::brokenSymlinkFallsBack()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString linkPath = dir.filePath(QStringLiteral("theme.json"));
    const QString missingTarget = dir.filePath(QStringLiteral("does-not-exist.json"));
    if (!QFile::link(missingTarget, linkPath))
        QSKIP("Symlinks are not supported on this filesystem");

    Theme theme(linkPath);
    QVERIFY(theme.usingFallback());
    QVERIFY(theme.warning().contains(QStringLiteral("symlink")));
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FFD60A")));
}

void TestMnemora::themeReloadsOnFileChange()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString themePath = dir.filePath(QStringLiteral("theme.json"));
    QVERIFY(writeTextFile(themePath, externalThemeJson(QStringLiteral("#FF0000"))));

    Theme theme(themePath);
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FF0000")));
    QSignalSpy spy(&theme, &Theme::changed);

    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nQtObject { property color accent: theme.accent; property color bg: theme.background }",
                      QUrl());
    QScopedPointer<QObject> probe(component.create());
    QVERIFY(probe);
    QCOMPARE(probe->property("accent").value<QColor>(), QColor(QStringLiteral("#FF0000")));
    QCOMPARE(probe->property("bg").value<QColor>(), QColor(QStringLiteral("#101010")));

    QVERIFY(writeTextFile(themePath, externalThemeJson(QStringLiteral("#00FF00"), QStringLiteral("renamed"))));
    QTRY_VERIFY_WITH_TIMEOUT(spy.count() > 0, 4000);
    QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QColor(QStringLiteral("#00FF00")), 4000);
    QTRY_COMPARE_WITH_TIMEOUT(probe->property("accent").value<QColor>(), QColor(QStringLiteral("#00FF00")),
                              4000);
    QCOMPARE(theme.name(), QStringLiteral("renamed"));

    QVERIFY(writeTextFile(themePath, "not json"));
    QTRY_VERIFY_WITH_TIMEOUT(theme.usingFallback(), 4000);
    QVERIFY(!theme.warning().isEmpty());
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#FFD60A")));

    QVERIFY(writeTextFile(themePath, externalThemeJson(QStringLiteral("#0000FF"), QStringLiteral("restored"))));
    QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QColor(QStringLiteral("#0000FF")), 4000);
    QTRY_VERIFY_WITH_TIMEOUT(!theme.usingFallback(), 4000);
    QVERIFY(theme.warning().isEmpty());
}

void TestMnemora::themeSymlinkRetargets()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString themeA = dir.filePath(QStringLiteral("a.json"));
    const QString themeB = dir.filePath(QStringLiteral("b.json"));
    const QString linkPath = dir.filePath(QStringLiteral("theme.json"));
    QVERIFY(writeTextFile(themeA, externalThemeJson(QStringLiteral("#112233"), QStringLiteral("a"))));
    QVERIFY(writeTextFile(themeB, externalThemeJson(QStringLiteral("#445566"), QStringLiteral("b"))));
    if (!QFile::link(themeA, linkPath))
        QSKIP("Symlinks are not supported on this filesystem");

    Theme theme(linkPath);
    QCOMPARE(theme.accent(), QColor(QStringLiteral("#112233")));
    QCOMPARE(theme.name(), QStringLiteral("a"));

    QVERIFY(QFile::remove(linkPath));
    QVERIFY(QFile::link(themeB, linkPath));
    QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QColor(QStringLiteral("#445566")), 4000);
    QCOMPARE(theme.name(), QStringLiteral("b"));
    QVERIFY(!theme.usingFallback());
}

void TestMnemora::translatorCatalogsMatch()
{
    const auto readCatalog = [](const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return QJsonObject();
        return QJsonDocument::fromJson(file.readAll()).object();
    };
    const QJsonObject en = readCatalog(QStringLiteral(":/i18n/en.json"));
    const QJsonObject ru = readCatalog(QStringLiteral(":/i18n/ru.json"));
    QVERIFY(!en.isEmpty());
    QVERIFY(!ru.isEmpty());
    QCOMPARE(en.keys(), ru.keys());
    for (auto it = en.constBegin(); it != en.constEnd(); ++it) {
        QVERIFY2(it.value().isString() && !it.value().toString().isEmpty(), qPrintable(it.key()));
        QVERIFY2(ru.value(it.key()).isString() && !ru.value(it.key()).toString().isEmpty(),
                 qPrintable(it.key()));
    }
    Translator ruTranslator(QStringLiteral("ru_RU"));
    Translator enTranslator(QStringLiteral("en_US"));
    QVERIFY(ruTranslator.t(QStringLiteral("git.commit.title")) != QStringLiteral("git.commit.title"));
    QVERIFY(enTranslator.t(QStringLiteral("git.commit.title")) != QStringLiteral("git.commit.title"));
    QVERIFY(ruTranslator.t(QStringLiteral("git.commit.title")) != enTranslator.t(QStringLiteral("git.commit.title")));
}

void TestMnemora::fileBrowserNavigatesAndCreatesFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("parent/child"))));
    QVERIFY(writeTextFile(dir.filePath(QStringLiteral("parent/file.txt")), "x"));

    FileBrowser browser;
    QVERIFY(browser.setPath(dir.filePath(QStringLiteral("parent"))));
    QCOMPARE(browser.currentPath(), QFileInfo(dir.filePath(QStringLiteral("parent"))).canonicalFilePath());
    QVERIFY(browser.entries().size() >= 2);
    QVERIFY(browser.breadcrumbs().size() >= 2);
    QCOMPARE(browser.entries().first().toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("child"));
    QVERIFY(browser.entries().first().toMap().value(QStringLiteral("isDir")).toBool());

    const QString child = QFileInfo(dir.filePath(QStringLiteral("parent/child"))).canonicalFilePath();
    browser.setPreviewPath(child);
    QCOMPARE(browser.previewPath(), child);
    QVERIFY(browser.previewErrorKey().isEmpty());
    QVERIFY(browser.previewEntries().isEmpty());
    QVERIFY(writeTextFile(child + QStringLiteral("/inside.txt"), "y"));
    browser.refresh();
    QCOMPARE(browser.previewEntries().size(), 1);
    QCOMPARE(browser.previewEntries().first().toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("inside.txt"));

    QCOMPARE(browser.createFolder(QStringLiteral("new-dir")), QString());
    QVERIFY(QFileInfo(browser.currentPath() + QStringLiteral("/new-dir")).isDir());
    QCOMPARE(browser.createFolder(QStringLiteral("new-dir")), QStringLiteral("error.vault.name_exists"));
    QCOMPARE(browser.createFolder(QStringLiteral("../bad")), QStringLiteral("error.vault.invalid_name"));

    QVERIFY(browser.setPath(browser.currentPath() + QStringLiteral("/child")));
    QCOMPARE(browser.currentName(), QStringLiteral("child"));
    browser.goUp();
    QCOMPARE(browser.currentName(), QStringLiteral("parent"));
    QVERIFY(browser.setPath(dir.filePath(QStringLiteral("parent/file.txt"))));
    QCOMPARE(browser.currentName(), QStringLiteral("parent"));

    const QString home = QFileInfo(QDir::homePath()).canonicalFilePath();
    QVERIFY(browser.setPath(home));
    QVERIFY(!browser.breadcrumbs().isEmpty());
    QCOMPARE(browser.breadcrumbs().first().toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("~"));
    QCOMPARE(QFileInfo(browser.breadcrumbs().first().toMap().value(QStringLiteral("path")).toString())
                 .canonicalFilePath(), home);
    QCOMPARE(browser.columns().size(), browser.breadcrumbs().size());
    QCOMPARE(QFileInfo(browser.columns().first().toMap().value(QStringLiteral("path")).toString())
                 .canonicalFilePath(), home);

    QVERIFY(browser.goTyped(QStringLiteral("~")));
    QCOMPARE(browser.currentPath(), home);
    QVERIFY(browser.takeTypedSelection().isEmpty());
    QVERIFY(browser.goTyped(QStringLiteral("~/")));
    QCOMPARE(browser.currentPath(), home);
    const QString typedFile = dir.filePath(QStringLiteral("parent/file.txt"));
    QVERIFY(browser.goTyped(typedFile));
    QCOMPARE(browser.currentPath(), QFileInfo(dir.filePath(QStringLiteral("parent"))).canonicalFilePath());
    QCOMPARE(QFileInfo(browser.takeTypedSelection()).canonicalFilePath(),
             QFileInfo(typedFile).canonicalFilePath());
    QVERIFY(!browser.goTyped(dir.filePath(QStringLiteral("parent/missing"))));
    QCOMPARE(browser.errorKey(), QStringLiteral("error.folder_not_found"));
}

void TestMnemora::settingsRecentFoldersPersist()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QStringList created;
    for (int i = 0; i < 9; ++i) {
        const QString path = dir.filePath(QStringLiteral("folder-%1").arg(i));
        QVERIFY(QDir().mkpath(path));
        created.append(QFileInfo(path).canonicalFilePath());
    }

    const QString settingsPath = dir.filePath(QStringLiteral("config/settings.json"));
    Settings settings(settingsPath);
    for (const QString &folder : created)
        QVERIFY(settings.addRecentFolder(folder));

    QCOMPARE(settings.recentFolders().size(), Settings::MaxRecentFolders);
    QCOMPARE(settings.recentFolders().first(), created.last());
    QVERIFY(!settings.recentFolders().contains(created.first()));

    QVERIFY(settings.addRecentFolder(created.at(4)));
    QCOMPARE(settings.recentFolders().first(), created.at(4));
    QCOMPARE(settings.recentFolders().size(), Settings::MaxRecentFolders);

    Settings reloaded(settingsPath);
    QCOMPARE(reloaded.recentFolders(), settings.recentFolders());

    reloaded.removeRecentFolder(created.at(4));
    QVERIFY(!reloaded.recentFolders().contains(created.at(4)));

    reloaded.clearRecentFolders();
    QVERIFY(reloaded.recentFolders().isEmpty());
    QVERIFY(!reloaded.addRecentFolder(dir.filePath(QStringLiteral("missing"))));
}

void TestMnemora::controllerSelectionsAndErrors()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(folder));
    const QString file = dir.filePath(QStringLiteral("note.md"));
    QVERIFY(writeTextFile(file, "# Note\n"));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);

    controller.selectFile(QStringLiteral("file://") + file);
    QCOMPARE(controller.selectedKind(), QStringLiteral("file"));
    QCOMPARE(controller.selectedPath(), QFileInfo(file).absoluteFilePath());
    QVERIFY(controller.errorKey().isEmpty());

    controller.selectFolder(folder);
    QCOMPARE(controller.selectedKind(), QStringLiteral("folder"));
    QCOMPARE(controller.selectedPath(), QFileInfo(folder).canonicalFilePath());
    QCOMPARE(controller.recentFolders().size(), 1);

    controller.selectFile(dir.filePath(QStringLiteral("missing.md")));
    QCOMPARE(controller.errorKey(), QStringLiteral("error.file_not_found"));

    controller.openRecentFolder(dir.filePath(QStringLiteral("removed-vault")));
    QCOMPARE(controller.errorKey(), QStringLiteral("error.recent_missing"));

    controller.selectClone();
    QCOMPARE(controller.selectedKind(), QStringLiteral("clone"));
    QVERIFY(controller.selectedPath().isEmpty());
    QVERIFY(controller.errorKey().isEmpty());

    controller.goHome();
    QVERIFY(!controller.hasSelection());
}

void TestMnemora::translatorFollowsLocale()
{
    Translator ru(QStringLiteral("ru_RU.UTF-8"));
    QCOMPARE(ru.language(), QStringLiteral("ru"));
    QCOMPARE(ru.t(QStringLiteral("welcome.open_folder")), QStringLiteral("Открыть папку"));
    QCOMPARE(ru.t(QStringLiteral("missing.key")), QStringLiteral("missing.key"));

    Translator en(QStringLiteral("en_US.UTF-8"));
    QCOMPARE(en.language(), QStringLiteral("en"));
    QCOMPARE(en.t(QStringLiteral("welcome.open_folder")), QStringLiteral("Open folder"));

    Translator fallback(QStringLiteral("de_DE.UTF-8"));
    QCOMPARE(fallback.language(), QStringLiteral("en"));
    QCOMPARE(fallback.t(QStringLiteral("welcome.open_folder")), QStringLiteral("Open folder"));
}

void TestMnemora::cliHeadlessCommands()
{
    const QString binary = qEnvironmentVariable("MNEMORA_BIN");
    if (binary.isEmpty())
        QSKIP("MNEMORA_BIN is not set; run through bin/test");

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("DISPLAY"));
    env.remove(QStringLiteral("WAYLAND_DISPLAY"));
    env.remove(QStringLiteral("QT_QPA_PLATFORM"));
    env.remove(QStringLiteral("MNEMORA_SMOKE_TEST"));

    const auto run = [&](const QStringList &arguments, QByteArray *standardOutput,
                         QByteArray *standardError) {
        QProcess process;
        process.setProcessEnvironment(env);
        process.start(binary, arguments);
        if (!process.waitForFinished(4000)) {
            process.kill();
            process.waitForFinished(1000);
            return -1;
        }
        if (standardOutput)
            *standardOutput = process.readAllStandardOutput();
        if (standardError)
            *standardError = process.readAllStandardError();
        return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    };

    QByteArray out;
    QByteArray err;
    QCOMPARE(run({QStringLiteral("--version")}, &out, &err), 0);
    const QString versionOut = QString::fromLocal8Bit(out).trimmed();
    QVERIFY2(QRegularExpression(QStringLiteral("^mnemora \\d+\\.\\d+\\.\\d+$")).match(versionOut).hasMatch(),
             qPrintable(versionOut));

    out.clear();
    err.clear();
    QCOMPARE(run({QStringLiteral("--help")}, &out, &err), 0);
    QVERIFY(QString::fromLocal8Bit(out).contains(QStringLiteral("Usage: mnemora")));

    out.clear();
    err.clear();
    QCOMPARE(run({QStringLiteral("--definitely-unknown")}, &out, &err), 2);
    QVERIFY(QString::fromLocal8Bit(err).contains(QStringLiteral("unknown option")));
}

void TestMnemora::pieceTableEditsAndLineIndex()
{
    PieceTable table(QStringLiteral("a\nbb\nccc"));
    verifyLineIndex(table);
    QCOMPARE(table.lineCount(), 3);
    QCOMPARE(table.lineText(1), QStringLiteral("bb"));

    table.replace(1, 3, QStringLiteral("X"));
    QCOMPARE(table.toText(), QStringLiteral("aX\nccc"));
    verifyLineIndex(table);

    table.replace(2, 1, QString());
    QCOMPARE(table.toText(), QStringLiteral("aXccc"));
    verifyLineIndex(table);

    table.replace(table.length(), 0, QStringLiteral("\nend\n"));
    QCOMPARE(table.toText(), QStringLiteral("aXccc\nend\n"));
    QCOMPARE(table.lineCount(), 3);
    verifyLineIndex(table);

    table.replace(0, table.length(), QString());
    QVERIFY(table.isEmpty());
    verifyLineIndex(table);

    table.replace(0, 0, QStringLiteral("first\nsecond"));
    QCOMPARE(table.toText(), QStringLiteral("first\nsecond"));
    verifyLineIndex(table);

    PieceTable random(QStringLiteral("alpha\nbeta\ngamma\ndelta\n"));
    const QStringList inserts{
        QString(), QStringLiteral("x"), QStringLiteral("\n"),
        QStringLiteral("YZ\nQ"), QStringLiteral("\n\n")
    };
    quint32 seed = 0x12345678u;
    for (int i = 0; i < 200; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const qint64 pos = static_cast<qint64>(seed % static_cast<quint32>(random.length() + 1));
        seed = seed * 1664525u + 1013904223u;
        const qint64 maxRemove = qMin<qint64>(4, random.length() - pos);
        const qint64 remove = static_cast<qint64>(seed % static_cast<quint32>(maxRemove + 1));
        seed = seed * 1664525u + 1013904223u;
        const QString &insert = inserts.at(static_cast<int>(seed % static_cast<quint32>(inserts.size())));
        random.replace(pos, remove, insert);
        verifyLineIndex(random);
    }
}

void TestMnemora::encodingRoundTrip()
{
    using namespace TextCodec;
    const QString unicodeText = QStringLiteral("Привет, мир!\nHello — café 😀\n");
    struct UnicodeCase {
        Encoding encoding;
        bool bom;
    };
    const QVector<UnicodeCase> unicodeCases{
        {Encoding::Utf8, false}, {Encoding::Utf8, true},
        {Encoding::Utf16LE, false}, {Encoding::Utf16LE, true},
        {Encoding::Utf16BE, false}, {Encoding::Utf16BE, true},
        {Encoding::Utf32LE, false}, {Encoding::Utf32LE, true},
        {Encoding::Utf32BE, false}, {Encoding::Utf32BE, true}
    };
    for (const UnicodeCase &item : unicodeCases) {
        bool ok = false;
        QString error;
        const QByteArray bytes = encode(unicodeText, item.encoding, item.bom, &ok, &error);
        QVERIFY2(ok, qPrintable(error));
        QVERIFY(!bytes.isEmpty());

        const DecodeResult explicitDecoded = decode(bytes, item.encoding);
        QVERIFY2(explicitDecoded.ok, qPrintable(explicitDecoded.error));
        QCOMPARE(explicitDecoded.text, unicodeText);
        QCOMPARE(explicitDecoded.encoding, item.encoding);
        QCOMPARE(explicitDecoded.bom, item.bom);

        if (item.bom) {
            const DecodeResult detected = detect(bytes);
            QVERIFY2(detected.ok, qPrintable(detected.error));
            QVERIFY(!detected.ambiguous);
            QCOMPARE(detected.encoding, item.encoding);
            QCOMPARE(detected.text, unicodeText);
            QVERIFY(detected.bom);
        }
    }

    struct LegacyCase {
        Encoding encoding;
        QString text;
    };
    const QVector<LegacyCase> legacyCases{
        {Encoding::Windows1251, QStringLiteral("Привет, мир! Ёлка — тест №1")},
        {Encoding::Windows1252, QStringLiteral("Café — “quote” €")},
        {Encoding::Koi8R, QStringLiteral("Привет, мир! Ёлка")},
        {Encoding::Iso8859_1, QStringLiteral("Café naïve")},
        {Encoding::Iso8859_5, QStringLiteral("Привет, мир! Ёлка №1")}
    };
    for (const LegacyCase &item : legacyCases) {
        bool ok = false;
        QString error;
        const QByteArray bytes = encode(item.text, item.encoding, false, &ok, &error);
        QVERIFY2(ok, qPrintable(error));

        const DecodeResult decoded = decode(bytes, item.encoding);
        QVERIFY2(decoded.ok, qPrintable(decoded.error));
        QCOMPARE(decoded.text, item.text);
        QVERIFY(!decoded.bom);

        const DecodeResult detected = detect(bytes);
        QVERIFY(detected.ambiguous);
        QVERIFY(!detected.binary);
        QVERIFY(!detected.ok);
    }

    bool ok = false;
    const QByteArray cp1251 = encode(QStringLiteral("Привет"), Encoding::Windows1251, false, &ok);
    QVERIFY(ok);
    QCOMPARE(detect(cp1251).suggested, Encoding::Windows1251);

    const QByteArray utf16le = encode(QStringLiteral("Hello\nWorld"), Encoding::Utf16LE, false, &ok);
    QVERIFY(ok);
    const DecodeResult utf16Detected = detect(utf16le);
    QVERIFY(utf16Detected.ok);
    QCOMPARE(utf16Detected.encoding, Encoding::Utf16LE);
    QVERIFY(!utf16Detected.bom);
    QCOMPARE(utf16Detected.text, QStringLiteral("Hello\nWorld"));

    const QByteArray utf16be = encode(QStringLiteral("Hello\nWorld"), Encoding::Utf16BE, false, &ok);
    QVERIFY(ok);
    const DecodeResult utf16BeDetected = detect(utf16be);
    QVERIFY(utf16BeDetected.ok);
    QCOMPARE(utf16BeDetected.encoding, Encoding::Utf16BE);
    QCOMPARE(utf16BeDetected.text, QStringLiteral("Hello\nWorld"));

    const DecodeResult empty = detect(QByteArray());
    QVERIFY(empty.ok);
    QCOMPARE(empty.encoding, Encoding::Utf8);
    QVERIFY(empty.text.isEmpty());
}

void TestMnemora::encodingErrorsAndDetection()
{
    using namespace TextCodec;
    QVERIFY(!decode(QByteArray::fromHex("C328"), Encoding::Utf8).ok);
    QVERIFY(!decode(QByteArray::fromHex("FFFE41"), Encoding::Utf16LE).ok);
    QVERIFY(!decode(QByteArray::fromHex("FFFE000000F0FFFF"), Encoding::Utf32LE).ok);

    bool ok = true;
    QString error;
    const QByteArray bad = encode(QStringLiteral("中文"), Encoding::Windows1251, false, &ok, &error);
    QVERIFY(!ok);
    QVERIFY(bad.isEmpty());
    QVERIFY(error.contains(QStringLiteral("cannot be encoded")));

    const DecodeResult binary = detect(QByteArray::fromHex("89504E470D0A1A0A0000000D"));
    QVERIFY(binary.binary);
    QVERIFY(!binary.ok);

    const DecodeResult invalidUtf8 = detect(QByteArray::fromHex("C328"));
    QVERIFY(invalidUtf8.ambiguous);
    QVERIFY(!invalidUtf8.binary);

    const DecodeResult bomNul = decode(QByteArray::fromHex("EFBBBF00"), Encoding::Utf8);
    QVERIFY(bomNul.binary);
    QVERIFY(!bomNul.ok);
    const DecodeResult detectedBomNul = detect(QByteArray::fromHex("EFBBBF00"));
    QVERIFY(detectedBomNul.binary);
    QVERIFY(!detectedBomNul.ok);
}

void TestMnemora::documentPreservesBytesEncodingAndEol()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("bom-crlf.txt"));
    const QByteArray original = QByteArray::fromHex("EFBBBF") + QByteArray("one\r\ntwo\r\nthree");
    QVERIFY(writeBytes(path, original));

    TextDocument document;
    const TextDocument::OpenOutcome opened = document.openFile(path);
    QCOMPARE(opened.status, TextDocument::OpenStatus::Ok);
    QVERIFY(!document.isModified());
    QCOMPARE(document.encodingId(), QStringLiteral("utf-8"));
    QVERIFY(document.hasBom());
    QCOMPARE(document.lineEndingName(), QStringLiteral("CRLF"));
    QVERIFY(!document.hasMixedLineEndings());
    QCOMPARE(document.lineCount(), 3);
    QCOMPARE(document.text(), QStringLiteral("one\ntwo\nthree"));

    QByteArray bytes;
    QCOMPARE(document.serializeBytes(&bytes).status, TextDocument::SaveStatus::Ok);
    QCOMPARE(bytes, original);

    document.edit(document.text().indexOf(QStringLiteral("two")), 3, QStringLiteral("TWO"));
    QVERIFY(document.isModified());
    QCOMPARE(document.serializeBytes(&bytes).status, TextDocument::SaveStatus::Ok);
    const QByteArray expected = QByteArray::fromHex("EFBBBF") + QByteArray("one\r\nTWO\r\nthree");
    QCOMPARE(bytes, expected);
    QVERIFY(!bytes.endsWith('\n'));

    const TextDocument::SaveOutcome saved = document.save();
    QCOMPARE(saved.status, TextDocument::SaveStatus::Ok);
    QVERIFY(!document.isModified());
    QCOMPARE(readBytes(path), expected);
    QCOMPARE(document.encodingId(), QStringLiteral("utf-8"));
    QVERIFY(document.hasBom());
    QCOMPARE(document.lineEndingName(), QStringLiteral("CRLF"));
}

void TestMnemora::documentMixedLineEndingsRequireConfirmation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("mixed.txt"));
    QVERIFY(writeBytes(path, QByteArray("a\r\nb\nc\r\n")));

    TextDocument document;
    QCOMPARE(document.openFile(path).status, TextDocument::OpenStatus::Ok);
    QVERIFY(document.hasMixedLineEndings());
    QCOMPARE(document.lineEndingName(), QStringLiteral("CRLF"));
    QCOMPARE(document.text(), QStringLiteral("a\nb\nc\n"));

    document.edit(document.length(), 0, QStringLiteral("d\n"));
    QByteArray bytes;
    QCOMPARE(document.serializeBytes(&bytes, false).status, TextDocument::SaveStatus::MixedLineEndings);
    QCOMPARE(document.serializeBytes(&bytes, true).status, TextDocument::SaveStatus::Ok);
    const QByteArray expected("a\r\nb\r\nc\r\nd\r\n");
    QCOMPARE(bytes, expected);

    QCOMPARE(document.save({}, false).status, TextDocument::SaveStatus::MixedLineEndings);
    QCOMPARE(readBytes(path), QByteArray("a\r\nb\nc\r\n"));
    QCOMPARE(document.save({}, true).status, TextDocument::SaveStatus::Ok);
    QVERIFY(!document.hasMixedLineEndings());
    QCOMPARE(readBytes(path), expected);
}

void TestMnemora::documentExternalConflictAndForceSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("external.txt"));
    QVERIFY(writeBytes(path, QByteArray("one\n")));

    TextDocument document;
    QCOMPARE(document.openFile(path).status, TextDocument::OpenStatus::Ok);
    QVERIFY(writeBytes(path, QByteArray("two\n")));
    document.refreshExternalState();
    QCOMPARE(document.externalStateValue(), FileIO::ExternalState::Changed);

    document.edit(0, 0, QStringLiteral("mine "));
    QCOMPARE(document.save().status, TextDocument::SaveStatus::Conflict);
    QCOMPARE(readBytes(path), QByteArray("two\n"));

    FileIO::SaveOptions force;
    force.forceOverwrite = true;
    QCOMPARE(document.save(force).status, TextDocument::SaveStatus::Ok);
    QCOMPARE(readBytes(path), QByteArray("mine one\n"));
    QVERIFY(!document.isModified());
    QCOMPARE(document.externalStateValue(), FileIO::ExternalState::Unchanged);

    QVERIFY(QFile::remove(path));
    document.refreshExternalState();
    QCOMPARE(document.externalStateValue(), FileIO::ExternalState::Deleted);
    QCOMPARE(document.save().status, TextDocument::SaveStatus::Conflict);
    QVERIFY(!QFileInfo::exists(path));

    QCOMPARE(document.save(force).status, TextDocument::SaveStatus::Ok);
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(readBytes(path), QByteArray("mine one\n"));
}

void TestMnemora::documentLegacyEncodingManualOpen()
{
    using namespace TextCodec;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("cp1251.txt"));
    bool ok = false;
    const QByteArray encoded = encode(QStringLiteral("Привет\r\nмир"), Encoding::Windows1251, false, &ok);
    QVERIFY(ok);
    QVERIFY(writeBytes(path, encoded));

    TextDocument document;
    TextDocument::OpenOutcome outcome = document.openFile(path);
    QCOMPARE(outcome.status, TextDocument::OpenStatus::EncodingChoiceRequired);
    QCOMPARE(outcome.suggested, Encoding::Windows1251);

    outcome = document.openFile(path, Encoding::Windows1251);
    QCOMPARE(outcome.status, TextDocument::OpenStatus::Ok);
    QCOMPARE(document.encodingId(), QStringLiteral("windows-1251"));
    QVERIFY(!document.hasBom());
    QCOMPARE(document.lineEndingName(), QStringLiteral("CRLF"));
    QCOMPARE(document.text(), QStringLiteral("Привет\nмир"));

    document.edit(document.length(), 0, QStringLiteral("!\n"));
    QCOMPARE(document.save().status, TextDocument::SaveStatus::Ok);
    const QByteArray saved = readBytes(path);
    QVERIFY(!saved.startsWith(QByteArray::fromHex("EFBBBF")));
    const DecodeResult check = decode(saved, Encoding::Windows1251);
    QVERIFY(check.ok);
    QCOMPARE(check.text, QStringLiteral("Привет\r\nмир!\r\n"));
}

void TestMnemora::documentSymlinkAndHardlinkSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString target = dir.filePath(QStringLiteral("real.conf"));
    const QString link = dir.filePath(QStringLiteral("link.conf"));
    QVERIFY(writeBytes(target, QByteArray("hello\n")));
    QVERIFY(QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                              | QFileDevice::ReadGroup));
    if (!QFile::link(target, link))
        QSKIP("Symlinks are not supported on this filesystem");

    {
        TextDocument document;
        QCOMPARE(document.openFile(link).status, TextDocument::OpenStatus::Ok);
        document.edit(0, 0, QStringLiteral("X"));
        QCOMPARE(document.save().status, TextDocument::SaveStatus::Ok);
        QVERIFY(QFileInfo(link).isSymLink());
        QCOMPARE(QFileInfo(link).canonicalFilePath(), QFileInfo(target).canonicalFilePath());
        QCOMPARE(readBytes(link), QByteArray("Xhello\n"));
        QCOMPARE(readBytes(target), QByteArray("Xhello\n"));
        const QFile::Permissions permissions = QFile::permissions(target);
        QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(permissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!permissions.testFlag(QFileDevice::WriteGroup));
    }

    const QString base = dir.filePath(QStringLiteral("shared.txt"));
    const QString hard = dir.filePath(QStringLiteral("shared-hard.txt"));
    QVERIFY(writeBytes(base, QByteArray("data\n")));
    QCOMPARE(::link(QFile::encodeName(base).constData(), QFile::encodeName(hard).constData()), 0);

    TextDocument document;
    QCOMPARE(document.openFile(base).status, TextDocument::OpenStatus::Ok);
    document.edit(document.length(), 0, QStringLiteral("!"));
    QCOMPARE(document.save().status, TextDocument::SaveStatus::NeedsInPlace);
    QCOMPARE(readBytes(base), QByteArray("data\n"));

    FileIO::SaveOptions inPlace;
    inPlace.allowInPlace = true;
    QCOMPARE(document.save(inPlace).status, TextDocument::SaveStatus::Ok);
    QCOMPARE(readBytes(base), QByteArray("data\n!"));
    QCOMPARE(readBytes(hard), QByteArray("data\n!"));
    struct stat st{};
    QCOMPARE(::stat(QFile::encodeName(base).constData(), &st), 0);
    QCOMPARE(static_cast<int>(st.st_nlink), 2);
}

void TestMnemora::documentUndoRedoAndModifiedState()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("undo.txt"));
    QVERIFY(writeBytes(path, QByteArray("abc\ndef")));

    TextDocument document;
    QCOMPARE(document.openFile(path).status, TextDocument::OpenStatus::Ok);
    QVERIFY(!document.isModified());
    QVERIFY(!document.canUndo());
    QVERIFY(!document.canRedo());

    document.edit(0, 0, QStringLiteral("X"));
    QCOMPARE(document.text(), QStringLiteral("Xabc\ndef"));
    QVERIFY(document.isModified());
    QVERIFY(document.canUndo());

    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("abc\ndef"));
    QVERIFY(!document.isModified());
    QVERIFY(document.canRedo());

    QVERIFY(document.redo());
    QCOMPARE(document.text(), QStringLiteral("Xabc\ndef"));
    QVERIFY(document.isModified());

    QVERIFY(document.undo());
    document.edit(0, 0, QStringLiteral("Y"));
    QVERIFY(!document.canRedo());
    QCOMPARE(document.text(), QStringLiteral("Yabc\ndef"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("abc\ndef"));
    QVERIFY(!document.isModified());

    document.edit(document.length(), 0, QStringLiteral("\nghi"));
    QCOMPARE(document.lineCount(), 3);
    QCOMPARE(document.lineText(2), QStringLiteral("ghi"));
    QCOMPARE(document.save().status, TextDocument::SaveStatus::Ok);
    QVERIFY(!document.isModified());
    QVERIFY(document.undo());
    QVERIFY(document.isModified());
    QVERIFY(document.redo());
    QVERIFY(!document.isModified());
    QCOMPARE(readBytes(path), QByteArray("abc\ndef\nghi"));
}

void TestMnemora::controllerEncodingChoiceAndSave()
{
    using namespace TextCodec;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("note-cp1251.txt"));
    bool ok = false;
    const QByteArray encoded = encode(QStringLiteral("Привет\n"), Encoding::Windows1251, false, &ok);
    QVERIFY(ok);
    QVERIFY(writeBytes(path, encoded));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFile(path);
    QVERIFY(controller.encodingChoiceVisible());
    QVERIFY(!controller.editorOpen());
    QVERIFY(!controller.encodingChoices().isEmpty());
    const QVariantMap first = controller.encodingChoices().first().toMap();
    QCOMPARE(first.value(QStringLiteral("id")).toString(), QStringLiteral("windows-1251"));
    QVERIFY(first.value(QStringLiteral("recommended")).toBool());

    controller.confirmEncoding(QStringLiteral("windows-1251"));
    QVERIFY(!controller.encodingChoiceVisible());
    QVERIFY(controller.editorOpen());
    QCOMPARE(controller.selectedKind(), QStringLiteral("file"));
    QCOMPARE(controller.encodingLabel(), QStringLiteral("Windows-1251"));
    QVERIFY(!controller.editorModified());

    controller.document()->edit(controller.document()->length(), 0, QStringLiteral("!"));
    QVERIFY(controller.editorModified());
    QCOMPARE(controller.saveDocument(), 0);
    QVERIFY(!controller.editorModified());
    const DecodeResult saved = decode(readBytes(path), Encoding::Windows1251);
    QVERIFY(saved.ok);
    QCOMPARE(saved.text, QStringLiteral("Привет\n!"));

    controller.selectFolder(dir.path());
    QVERIFY(!controller.editorOpen());
    QCOMPARE(controller.selectedKind(), QStringLiteral("folder"));
    controller.goHome();
    QVERIFY(!controller.hasSelection());

    const QString binaryPath = dir.filePath(QStringLiteral("binary.bin"));
    QVERIFY(writeBytes(binaryPath, QByteArray::fromHex("000102030405")));
    controller.selectFile(binaryPath);
    QCOMPARE(controller.errorKey(), QStringLiteral("error.binary_file"));
    QVERIFY(!controller.editorOpen());
}

void TestMnemora::documentWatchesExternalChanges()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("watched.txt"));
    QVERIFY(writeBytes(path, QByteArray("first\n")));

    TextDocument document;
    QCOMPARE(document.openFile(path).status, TextDocument::OpenStatus::Ok);
    QCOMPARE(document.externalStateValue(), FileIO::ExternalState::Unchanged);
    QSignalSpy stateSpy(&document, &TextDocument::externalStateChanged);

    QVERIFY(writeBytes(path, QByteArray("second\n")));
    QTRY_VERIFY_WITH_TIMEOUT(document.externalStateValue() == FileIO::ExternalState::Changed, 4000);
    QVERIFY(stateSpy.count() > 0);
}

void TestMnemora::editorItemInputUndoSelectionAndIme()
{
    TextDocument document;
    document.loadSynthetic(QStringLiteral("abc\ndef"));

    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(500, 300));

    const auto pressKey = [&editor](int key, Qt::KeyboardModifiers modifiers = {},
                                    const QString &text = QString()) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
        QCoreApplication::sendEvent(&editor, &event);
    };
    const auto typeText = [&pressKey](const QString &text) {
        pressKey(Qt::Key_unknown, Qt::NoModifier, text);
    };

    typeText(QStringLiteral("X"));
    QCOMPARE(document.text(), QStringLiteral("Xabc\ndef"));
    QVERIFY(document.isModified());

    pressKey(Qt::Key_End);
    typeText(QStringLiteral("Y"));
    QCOMPARE(document.text(), QStringLiteral("XabcY\ndef"));

    pressKey(Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(document.text(), QStringLiteral("Xabc\ndef"));
    pressKey(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(document.text(), QStringLiteral("XabcY\ndef"));

    pressKey(Qt::Key_Home);
    pressKey(Qt::Key_Right, Qt::ShiftModifier);
    pressKey(Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(editor.selectionLength(), 2);
    pressKey(Qt::Key_Backspace);
    QCOMPARE(document.text(), QStringLiteral("bcY\ndef"));
    QCOMPARE(editor.selectionLength(), 0);

    pressKey(Qt::Key_Return);
    typeText(QStringLiteral("new"));
    QCOMPARE(document.text(), QStringLiteral("\nnewbcY\ndef"));

    QInputMethodEvent preedit(QStringLiteral("pre"), {});
    QCoreApplication::sendEvent(&editor, &preedit);
    QCOMPARE(document.text(), QStringLiteral("\nnewbcY\ndef"));
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("Ж"));
    QCoreApplication::sendEvent(&editor, &commit);
    QCOMPARE(document.text(), QStringLiteral("\nnewЖbcY\ndef"));
    QVERIFY(!document.text().isEmpty());
}

void TestMnemora::languageRegistryDetectsAll()
{
    const QVector<LanguageId> ids = LanguageRegistry::all();
    QCOMPARE(ids.size(), 37);
    for (LanguageId id : ids) {
        const QString name = LanguageRegistry::name(id);
        QVERIFY(!name.isEmpty());
        QCOMPARE(LanguageRegistry::fromName(name), id);
        QVERIFY(!LanguageRegistry::displayName(id).isEmpty());
    }

    const QVector<QPair<QString, LanguageId>> extensionCases{
        {QStringLiteral("a.c"), LanguageId::Cpp},
        {QStringLiteral("a.CPP"), LanguageId::Cpp},
        {QStringLiteral("a.rs"), LanguageId::Rust},
        {QStringLiteral("a.go"), LanguageId::Go},
        {QStringLiteral("a.py"), LanguageId::Python},
        {QStringLiteral("a.js"), LanguageId::JavaScript},
        {QStringLiteral("a.tsx"), LanguageId::TypeScript},
        {QStringLiteral("a.kt"), LanguageId::Kotlin},
        {QStringLiteral("a.swift"), LanguageId::Swift},
        {QStringLiteral("a.dart"), LanguageId::Dart},
        {QStringLiteral("a.scala"), LanguageId::Scala},
        {QStringLiteral("a.r"), LanguageId::R},
        {QStringLiteral("a.ps1"), LanguageId::PowerShell},
        {QStringLiteral("a.dockerfile"), LanguageId::Dockerfile},
        {QStringLiteral("a.mk"), LanguageId::Makefile},
        {QStringLiteral("a.nginx"), LanguageId::Nginx},
        {QStringLiteral("a.graphql"), LanguageId::GraphQL},
        {QStringLiteral("a.proto"), LanguageId::Protobuf},
        {QStringLiteral("a.tf"), LanguageId::Terraform},
        {QStringLiteral("a.ex"), LanguageId::Elixir},
        {QStringLiteral("a.hs"), LanguageId::Haskell},
        {QStringLiteral("a.zig"), LanguageId::Zig},
        {QStringLiteral("a.java"), LanguageId::Java},
        {QStringLiteral("a.cs"), LanguageId::CSharp},
        {QStringLiteral("a.php"), LanguageId::Php},
        {QStringLiteral("a.rb"), LanguageId::Ruby},
        {QStringLiteral("a.sh"), LanguageId::Shell},
        {QStringLiteral("a.lua"), LanguageId::Lua},
        {QStringLiteral("a.json"), LanguageId::Json},
        {QStringLiteral("a.jsonc"), LanguageId::Json},
        {QStringLiteral("a.yaml"), LanguageId::Yaml},
        {QStringLiteral("a.YML"), LanguageId::Yaml},
        {QStringLiteral("a.toml"), LanguageId::Toml},
        {QStringLiteral("a.ini"), LanguageId::Ini},
        {QStringLiteral("a.XML"), LanguageId::Xml},
        {QStringLiteral("a.html"), LanguageId::Html},
        {QStringLiteral("a.css"), LanguageId::Css},
        {QStringLiteral("a.sql"), LanguageId::Sql},
        {QStringLiteral("a.md"), LanguageId::Markdown}
    };
    for (const auto &item : extensionCases)
        QCOMPARE(LanguageRegistry::detect(item.first), item.second);

    QCOMPARE(LanguageRegistry::detect(QStringLiteral("Rakefile")), LanguageId::Ruby);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("Gemfile")), LanguageId::Ruby);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("/tmp/.bashrc")), LanguageId::Shell);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral(".zshrc")), LanguageId::Shell);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral(".profile")), LanguageId::Shell);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral(".bash_profile")), LanguageId::Shell);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral(".editorconfig")), LanguageId::Ini);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral(".gitconfig")), LanguageId::Ini);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("Dockerfile")), LanguageId::Dockerfile);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("Containerfile")), LanguageId::Dockerfile);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("Makefile")), LanguageId::Makefile);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("GNUmakefile")), LanguageId::Makefile);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("nginx.conf")), LanguageId::Nginx);
    QCOMPARE(LanguageRegistry::fromName(QStringLiteral("bash")), LanguageId::Shell);
    QCOMPARE(LanguageRegistry::fromName(QStringLiteral("ts")), LanguageId::TypeScript);

    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/usr/bin/env python3")),
             LanguageId::Python);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/bin/bash")),
             LanguageId::Shell);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/usr/bin/env node")),
             LanguageId::JavaScript);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/usr/bin/ruby")),
             LanguageId::Ruby);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/usr/bin/env lua5.4")),
             LanguageId::Lua);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("script"),
                                      QStringLiteral("#!/usr/bin/php")),
             LanguageId::Php);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("file.py"),
                                      QStringLiteral("#!/bin/bash")),
             LanguageId::Python);
    QCOMPARE(LanguageRegistry::detect(QStringLiteral("file.unknown"), QStringLiteral("#!/usr/bin/perl")),
             LanguageId::Plain);
}

void TestMnemora::lexersProduceRepresentativeTokens()
{
    {
        const QString line = QStringLiteral("int main() { return 42; } // note");
        const QVector<Token> tokens = lexSingle(LanguageId::Cpp, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QVERIFY(tokenTexts(line, tokens, TokenKind::Function).contains(QStringLiteral("main")));
    }
    {
        const QString line = QStringLiteral("fn main() { let x: i32 = 1; }");
        const QVector<Token> tokens = lexSingle(LanguageId::Rust, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
    }
    {
        const QString line = QStringLiteral("package main; func main() { x := 1 }");
        const QVector<Token> tokens = lexSingle(LanguageId::Go, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Python, QStringLiteral("@dec"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        tokens = lexSingle(LanguageId::Python, QStringLiteral("def hello(x):"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        tokens = lexSingle(LanguageId::Python, QStringLiteral("    # note"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Python, QStringLiteral("    return \"hi\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        tokens = lexSingle(LanguageId::Python, QStringLiteral("s = \"\"\"start"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Python, QStringLiteral("middle"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment) == false);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Python, QStringLiteral("end\"\"\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QCOMPARE(state.mode, quint16(0));
    }
    {
        const QString line = QStringLiteral("function greet(x) { return `hi ${x}`; }");
        const QVector<Token> tokens = lexSingle(LanguageId::JavaScript, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
    }
    {
        const QString line = QStringLiteral("public class Main { static int f() { return 1; } }");
        const QVector<Token> tokens = lexSingle(LanguageId::Java, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
    }
    {
        const QString line = QStringLiteral("public class Main { static int F() { return 1; } }");
        const QVector<Token> tokens = lexSingle(LanguageId::CSharp, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
    }
    {
        const QString line = QStringLiteral("<?php function f($x) { return \"s\"; } # note");
        const QVector<Token> tokens = lexSingle(LanguageId::Php, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Ruby, QStringLiteral("# note"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("def greet(name)"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("  @name = :sym"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Markup));
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("  \"hi\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("=begin"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("comment"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Ruby, QStringLiteral("=end"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QCOMPARE(state.mode, quint16(0));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Shell, QStringLiteral("#!/bin/bash"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Shell, QStringLiteral("NAME=1"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
        const QString line = QStringLiteral("if [ \"$NAME\" = \"1\" ]; then echo $NAME; fi # note");
        tokens = lexSingle(LanguageId::Shell, line, &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Type));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Lua, QStringLiteral("local s = [[long"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Lua, QStringLiteral("still"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        tokens = lexSingle(LanguageId::Lua, QStringLiteral("end]] x = 1"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
        QCOMPARE(state.mode, quint16(0));
        tokens = lexSingle(LanguageId::Lua, QStringLiteral("--[[ long"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Lua, QStringLiteral("comment ]]"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QCOMPARE(state.mode, quint16(0));
        const QString line = QStringLiteral("function f() return \"s\" end");
        tokens = lexSingle(LanguageId::Lua, line, &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
    }
    {
        const QString line = QStringLiteral("{\"key\": true, \"n\": 12.5}");
        const QVector<Token> tokens = lexSingle(LanguageId::Json, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
        QVERIFY(hasTokenKind(tokens, TokenKind::Operator));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Yaml, QStringLiteral("key: true"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        tokens = lexSingle(LanguageId::Yaml, QStringLiteral("block: |"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Operator));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Yaml, QStringLiteral("  text"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Yaml, QStringLiteral("next: 1"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Number));
        QCOMPARE(state.mode, quint16(0));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Toml, QStringLiteral("# note"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Toml, QStringLiteral("[table]"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        tokens = lexSingle(LanguageId::Toml, QStringLiteral("key = \"value\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        tokens = lexSingle(LanguageId::Toml, QStringLiteral("text = \"\"\"start"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Toml, QStringLiteral("middle"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Toml, QStringLiteral("end\"\"\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QCOMPARE(state.mode, quint16(0));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Ini, QStringLiteral("; note"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        tokens = lexSingle(LanguageId::Ini, QStringLiteral("[section]"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        tokens = lexSingle(LanguageId::Ini, QStringLiteral("key = true"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        tokens = lexSingle(LanguageId::Ini, QStringLiteral("quoted = \"x\""), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
    }
    {
        const QString line = QStringLiteral("<?xml version=\"1.0\"?><root a=\"b\"><!-- c --><![CDATA[x]]></root>");
        const QVector<Token> tokens = lexSingle(LanguageId::Xml, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Markup));
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
    }
    {
        const QString line = QStringLiteral("<div class=\"x\">text</div><script>let x = 1;</script>");
        const QVector<Token> tokens = lexSingle(LanguageId::Html, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(tokenTexts(line, tokens, TokenKind::Code).contains(QStringLiteral("let x = 1;")));
    }
    {
        const QString line = QStringLiteral(".btn { color: #fff; margin: 10px; } /* c */");
        const QVector<Token> tokens = lexSingle(LanguageId::Css, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
        QVERIFY(hasTokenKind(tokens, TokenKind::Tag));
        QVERIFY(hasTokenKind(tokens, TokenKind::Function));
        QCOMPARE(tokenCount(tokens, TokenKind::Number), 2);
    }
    {
        const QString line = QStringLiteral("SELECT id FROM users WHERE name = 'x' -- note");
        const QVector<Token> tokens = lexSingle(LanguageId::Sql, line);
        QVERIFY(hasTokenKind(tokens, TokenKind::Keyword));
        QVERIFY(hasTokenKind(tokens, TokenKind::String));
        QVERIFY(hasTokenKind(tokens, TokenKind::Comment));
    }
    {
        LexerState state;
        QVector<Token> tokens = lexSingle(LanguageId::Markdown, QStringLiteral("# Heading"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Heading));
        tokens = lexSingle(LanguageId::Markdown, QStringLiteral("> quote"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Quote));
        const QString inlineLine = QStringLiteral("[link](url) `code` **bold**");
        tokens = lexSingle(LanguageId::Markdown, inlineLine, &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Link));
        QVERIFY(hasTokenKind(tokens, TokenKind::Code));
        QVERIFY(hasTokenKind(tokens, TokenKind::Markup));
        tokens = lexSingle(LanguageId::Markdown, QStringLiteral("```cpp"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Code));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Markdown, QStringLiteral("int x;"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Code));
        QVERIFY(state.mode != 0);
        tokens = lexSingle(LanguageId::Markdown, QStringLiteral("```"), &state);
        QVERIFY(hasTokenKind(tokens, TokenKind::Code));
        QCOMPARE(state.mode, quint16(0));
    }
    struct ExtraLexerCase {
        LanguageId language;
        const char *line;
        TokenKind expected;
    };
    const ExtraLexerCase extraCases[] = {
        {LanguageId::TypeScript, "interface User { readonly name: string; } // note", TokenKind::Keyword},
        {LanguageId::TypeScript, "const x: number = 1; // note", TokenKind::Comment},
        {LanguageId::Kotlin, "fun main() { val x: Int = 1 }", TokenKind::Function},
        {LanguageId::Swift, "func greet(_ name: String) -> String { return name }", TokenKind::Type},
        {LanguageId::Dart, "void main() { final s = \"hi\"; }", TokenKind::String},
        {LanguageId::Scala, "object Main { def f(): Unit = 1 }", TokenKind::Type},
        {LanguageId::R, "x <- c(1, 2) # note", TokenKind::Comment},
        {LanguageId::PowerShell, "function Get-Item { param($Path) } # note", TokenKind::Keyword},
        {LanguageId::PowerShell, "echo $Path # note", TokenKind::Type},
        {LanguageId::Dockerfile, "FROM archlinux:latest # note", TokenKind::Keyword},
        {LanguageId::Makefile, "all: main # note", TokenKind::Comment},
        {LanguageId::Nginx, "server { listen 80; # note }", TokenKind::Keyword},
        {LanguageId::GraphQL, "type Query { user: String }", TokenKind::Keyword},
        {LanguageId::Protobuf, "message User { string name = 1; } // note", TokenKind::Type},
        {LanguageId::Terraform, "resource \"aws\" \"web\" { count = 1 } # note", TokenKind::String},
        {LanguageId::Elixir, "defmodule Demo do end # note", TokenKind::Keyword},
        {LanguageId::Haskell, "main = putStrLn \"hi\" -- note", TokenKind::Comment},
        {LanguageId::Zig, "const x: i32 = 1; // note", TokenKind::Type}
    };
    for (const ExtraLexerCase &testCase : extraCases) {
        const QString line = QString::fromLatin1(testCase.line);
        const QVector<Token> tokens = lexSingle(testCase.language, line);
        QVERIFY2(hasTokenKind(tokens, testCase.expected),
                 qPrintable(LanguageRegistry::name(testCase.language) + QStringLiteral(": ") + line));
    }
}

void TestMnemora::highlighterMultilineStateAndInvalidation()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("/* start\nstill comment\n*/ int x;\n")));

    Highlighter highlighter;
    highlighter.setDocument(&document);
    highlighter.setLanguage(LanguageId::Cpp);
    highlighter.requestLines(0, 3);
    QCOMPARE(highlighter.tokensForLine(0).size() > 0, true);
    QVERIFY(hasTokenKind(highlighter.tokensForLine(0), TokenKind::Comment));
    QVERIFY(hasTokenKind(highlighter.tokensForLine(1), TokenKind::Comment));
    QVERIFY(hasTokenKind(highlighter.tokensForLine(2), TokenKind::Comment));
    QVERIFY(hasTokenKind(highlighter.tokensForLine(2), TokenKind::Type));

    QSignalSpy invalidated(&document, &TextDocument::contentInvalidatedFrom);
    document.edit(0, 2, QString());
    QVERIFY(invalidated.count() > 0);
    highlighter.requestLines(0, 2);
    QVERIFY(!hasTokenKind(highlighter.tokensForLine(1), TokenKind::Comment));
    QVERIFY(!hasTokenKind(highlighter.tokensForLine(2), TokenKind::Comment));
    QVERIFY(hasTokenKind(highlighter.tokensForLine(2), TokenKind::Type));

    TextDocument markdown;
    QVERIFY(markdown.loadSynthetic(QStringLiteral("```\nint x;\n```\n# head\n")));
    Highlighter mdHighlighter;
    mdHighlighter.setDocument(&markdown);
    mdHighlighter.setLanguage(LanguageId::Markdown);
    mdHighlighter.requestLines(0, 3);
    QVERIFY(hasTokenKind(mdHighlighter.tokensForLine(1), TokenKind::Code));
    QVERIFY(hasTokenKind(mdHighlighter.tokensForLine(3), TokenKind::Heading));
}

void TestMnemora::highlighterLargeFileAndLongLine()
{
    const int maxLen = Highlighter::MaxHighlightLineLength;
    const QString longLine = QStringLiteral("/*") + QString(maxLen, QLatin1Char('a'));
    QVERIFY(longLine.size() > maxLen);
    TextDocument document;
    QVERIFY(document.loadSynthetic(longLine + QStringLiteral("\nint x;\n")));
    QVERIFY(!document.isLargeFileMode());

    Highlighter highlighter;
    highlighter.setDocument(&document);
    highlighter.setLanguage(LanguageId::Cpp);
    highlighter.requestLines(0, 1);
    QVERIFY(highlighter.tokensForLine(0).isEmpty());
    const QVector<Token> nextTokens = highlighter.tokensForLine(1);
    QVERIFY(hasTokenKind(nextTokens, TokenKind::Type));

    QString huge;
    huge.reserve(static_cast<qsizetype>(TextDocument::LargeFileThresholdBytes) + 16);
    const QString unit = QStringLiteral("int x;\n");
    while (huge.size() <= TextDocument::LargeFileThresholdBytes)
        huge.append(unit);
    TextDocument largeDocument;
    QVERIFY(largeDocument.loadSynthetic(huge));
    QVERIFY(largeDocument.isLargeFileMode());

    Highlighter largeHighlighter;
    largeHighlighter.setDocument(&largeDocument);
    largeHighlighter.setLanguage(LanguageId::Cpp);
    QVERIFY(!largeHighlighter.isEnabled());
    largeHighlighter.requestLines(0, 10);
    QVERIFY(largeHighlighter.tokensForLine(0).isEmpty());
    QVERIFY(!largeHighlighter.isLineStateReady(0));

    largeHighlighter.setLargeFileOverride(true);
    QVERIFY(largeHighlighter.isEnabled());
    largeHighlighter.requestLines(0, 10);
    QVERIFY(largeHighlighter.isLineStateReady(0));
    QVERIFY(!largeHighlighter.tokensForLine(0).isEmpty());
    largeHighlighter.setLargeFileOverride(false);
    QVERIFY(!largeHighlighter.isEnabled());
}

void TestMnemora::documentEditGroupsUndoRedoCancel()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("abcdef")));
    QSignalSpy invalidated(&document, &TextDocument::contentInvalidatedFrom);

    document.beginEditGroup();
    QVERIFY(document.isEditGroupActive());
    document.edit(5, 0, QStringLiteral("X"));
    document.edit(0, 0, QStringLiteral("Y"));
    QCOMPARE(document.text(), QStringLiteral("YabcdeXf"));
    QVERIFY(document.isModified());
    QVERIFY(invalidated.count() >= 2);
    document.endEditGroup();
    QVERIFY(!document.isEditGroupActive());
    QVERIFY(document.canUndo());
    QVERIFY(!document.canRedo());

    const int beforeUndo = invalidated.count();
    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("abcdef"));
    QVERIFY(!document.isModified());
    QVERIFY(document.canRedo());
    QVERIFY(invalidated.count() > beforeUndo);

    QVERIFY(document.redo());
    QCOMPARE(document.text(), QStringLiteral("YabcdeXf"));
    QVERIFY(document.isModified());

    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("abcdef"));
    QVERIFY(document.canRedo());

    document.beginEditGroup();
    document.edit(2, 1, QStringLiteral("ZZ"));
    document.edit(0, 0, QStringLiteral("Q"));
    QCOMPARE(document.text(), QStringLiteral("QabZZdef"));
    const int beforeCancel = invalidated.count();
    document.cancelEditGroup();
    QVERIFY(!document.isEditGroupActive());
    QCOMPARE(document.text(), QStringLiteral("abcdef"));
    QVERIFY(!document.isModified());
    QVERIFY(document.canRedo());
    QVERIFY(invalidated.count() > beforeCancel);

    QVERIFY(document.redo());
    QCOMPARE(document.text(), QStringLiteral("YabcdeXf"));

    document.beginEditGroup();
    document.endEditGroup();
    QCOMPARE(document.text(), QStringLiteral("YabcdeXf"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("abcdef"));
}

void TestMnemora::literalSearchAndLineMatches()
{
    {
        LiteralSearchScanner scanner(QStringLiteral("cat"), true, false);
        QVERIFY(scanner.isValid());
        const QString line = QStringLiteral("cat catalog CAT");
        const QVector<LiteralSearchScanner::Match> matches = scanner.findInLine(line, 0);
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches.at(0).start, qint64(0));
        QCOMPARE(matches.at(0).length, qint64(3));
        QCOMPARE(matches.at(1).start, qint64(4));
        QCOMPARE(matches.at(1).length, qint64(3));
    }
    {
        LiteralSearchScanner scanner(QStringLiteral("cat"), true, true);
        const QString line = QStringLiteral("cat scatter cat_ cat2 _cat cat!");
        const QVector<LiteralSearchScanner::Match> matches = scanner.findInLine(line, 10);
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches.at(0).start, qint64(10));
        QCOMPARE(matches.at(1).start, qint64(10 + line.size() - 4));
        for (const auto &match : matches) {
            const QString text = line.mid(static_cast<int>(match.start - 10),
                                           static_cast<int>(match.length));
            QCOMPARE(text, QStringLiteral("cat"));
        }
    }
    {
        LiteralSearchScanner scanner(QStringLiteral("Cat"), false, false);
        QCOMPARE(scanner.findInLine(QStringLiteral("Cat cAt catalog"), 0).size(), 3);
    }
    {
        LiteralSearchScanner scanner(QStringLiteral("Привет"), false, false);
        const QVector<LiteralSearchScanner::Match> matches =
            scanner.findInLine(QStringLiteral("привет ПРИВЕТ"), 0);
        QCOMPARE(matches.size(), 2);
    }
    {
        LiteralSearchScanner scanner(QStringLiteral("😀"), false, false);
        const QVector<LiteralSearchScanner::Match> matches =
            scanner.findInLine(QStringLiteral("a😀b😀"), 0);
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches.at(0).start, qint64(1));
        QCOMPARE(matches.at(0).length, qint64(2));
        QCOMPARE(matches.at(1).start, qint64(4));
    }
    {
        LiteralSearchScanner scanner(QStringLiteral("aa"), true, false);
        const QVector<LiteralSearchScanner::Match> matches =
            scanner.findInLine(QStringLiteral("aaaa"), 0);
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches.at(0).start, qint64(0));
        QCOMPARE(matches.at(1).start, qint64(2));
    }
    {
        LiteralSearchScanner invalid(QStringLiteral("a\nb"));
        QVERIFY(!invalid.isValid());
        QVERIFY(invalid.findInLine(QStringLiteral("a\nb"), 0).isEmpty());
        LiteralSearchScanner emptyQuery(QStringLiteral(""));
        QVERIFY(!emptyQuery.isValid());
        QVERIFY(emptyQuery.findInLine(QStringLiteral("abc"), 0).isEmpty());
    }
}

void TestMnemora::searchControllerNavigationAndReplace()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("one two one\ntwo one")));
    SearchController search(&document);
    search.openFind();
    search.setQuery(QStringLiteral("one"));
    QVERIFY(search.scanning());
    QTRY_VERIFY_WITH_TIMEOUT(!search.scanning(), 2000);
    QCOMPARE(search.matchCount(), 3);

    const QVector<LiteralSearchScanner::Match> line0 = search.matchesForLine(0);
    QCOMPARE(line0.size(), 2);
    QCOMPARE(line0.at(0).start, qint64(0));
    QCOMPARE(line0.at(1).start, qint64(8));
    const QVector<LiteralSearchScanner::Match> line1 = search.matchesForLine(1);
    QCOMPARE(line1.size(), 1);
    QCOMPARE(line1.at(0).start, qint64(16));

    search.findNext();
    QVERIFY(search.hasCurrentMatch());
    QCOMPARE(search.currentStart(), qint64(0));
    QCOMPARE(search.currentLength(), qint64(3));
    search.findNext();
    QCOMPARE(search.currentStart(), qint64(8));
    search.findNext();
    QCOMPARE(search.currentStart(), qint64(16));
    search.findNext();
    QCOMPARE(search.currentStart(), qint64(0));
    search.findPrevious();
    QCOMPARE(search.currentStart(), qint64(16));
    search.findPrevious();
    QCOMPARE(search.currentStart(), qint64(8));

    search.close();
    QVERIFY(!search.active());
    QVERIFY(!search.hasCurrentMatch());
    QCOMPARE(search.query(), QStringLiteral("one"));
    QVERIFY(search.matchesForLine(0).isEmpty());

    TextDocument replaceDocument;
    QVERIFY(replaceDocument.loadSynthetic(QStringLiteral("one two one")));
    SearchController replaceSearch(&replaceDocument);
    replaceSearch.openFind();
    replaceSearch.setQuery(QStringLiteral("one"));
    QTRY_VERIFY_WITH_TIMEOUT(!replaceSearch.scanning(), 2000);
    QCOMPARE(replaceSearch.matchCount(), 2);
    replaceSearch.setCursorOffset(0);
    replaceSearch.setReplacement(QStringLiteral("1"));
    replaceSearch.findNext();
    QCOMPARE(replaceSearch.currentStart(), qint64(0));
    replaceSearch.replaceCurrent();
    QCOMPARE(replaceDocument.text(), QStringLiteral("1 two one"));
    QVERIFY(replaceSearch.hasCurrentMatch());
    QCOMPARE(replaceSearch.currentStart(), qint64(6));
    QVERIFY(replaceDocument.undo());
    QCOMPARE(replaceDocument.text(), QStringLiteral("one two one"));

    TextDocument flagsDocument;
    QVERIFY(flagsDocument.loadSynthetic(QStringLiteral("Cat cat cat_ cat2")));
    SearchController flagsSearch(&flagsDocument);
    flagsSearch.openFind();
    flagsSearch.setQuery(QStringLiteral("cat"));
    QTRY_VERIFY_WITH_TIMEOUT(!flagsSearch.scanning(), 2000);
    QCOMPARE(flagsSearch.matchCount(), 4);
    flagsSearch.setCaseSensitive(true);
    QTRY_VERIFY_WITH_TIMEOUT(!flagsSearch.scanning(), 2000);
    QCOMPARE(flagsSearch.matchCount(), 3);
    flagsSearch.setCaseSensitive(false);
    flagsSearch.setWholeWord(true);
    QTRY_VERIFY_WITH_TIMEOUT(!flagsSearch.scanning(), 2000);
    QCOMPARE(flagsSearch.matchCount(), 2);
}

void TestMnemora::searchControllerReplaceAllUndoRedo()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("a a a\n")));
    SearchController search(&document);
    search.openFind();
    search.setQuery(QStringLiteral("a"));
    search.setReplacement(QStringLiteral("bb"));
    search.requestReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(search.replaceAllConfirmVisible(), 2000);
    QCOMPARE(search.replaceAllCount(), 3);
    search.cancelReplaceAll();
    QVERIFY(!search.replaceAllConfirmVisible());
    QCOMPARE(document.text(), QStringLiteral("a a a\n"));

    search.requestReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(search.replaceAllConfirmVisible(), 2000);
    QCOMPARE(search.replaceAllCount(), 3);
    search.confirmReplaceAll();
    QVERIFY(search.replaceAllRunning());
    QVERIFY(document.isEditGroupActive());
    QTRY_VERIFY_WITH_TIMEOUT(!search.replaceAllRunning(), 3000);
    QVERIFY(!document.isEditGroupActive());
    QCOMPARE(document.text(), QStringLiteral("bb bb bb\n"));
    QVERIFY(document.isModified());

    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("a a a\n"));
    QVERIFY(!document.isModified());
    QVERIFY(document.canRedo());
    QVERIFY(document.redo());
    QCOMPARE(document.text(), QStringLiteral("bb bb bb\n"));
    QVERIFY(document.isModified());

    TextDocument deleteDocument;
    QVERIFY(deleteDocument.loadSynthetic(QStringLiteral("x1x2x")));
    SearchController deleteSearch(&deleteDocument);
    deleteSearch.openFind();
    deleteSearch.setQuery(QStringLiteral("x"));
    deleteSearch.setReplacement(QString());
    deleteSearch.requestReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(deleteSearch.replaceAllConfirmVisible(), 2000);
    QCOMPARE(deleteSearch.replaceAllCount(), 3);
    deleteSearch.confirmReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(!deleteSearch.replaceAllRunning(), 3000);
    QCOMPARE(deleteDocument.text(), QStringLiteral("12"));
    QVERIFY(deleteDocument.undo());
    QCOMPARE(deleteDocument.text(), QStringLiteral("x1x2x"));
}

void TestMnemora::searchControllerCancelReplaceAllRun()
{
    const QString original = QStringLiteral("foo bar ").repeated(40000);
    TextDocument document;
    QVERIFY(document.loadSynthetic(original));
    SearchController search(&document);
    search.openFind();
    search.setQuery(QStringLiteral("foo"));
    search.setReplacement(QStringLiteral("x"));
    search.requestReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(search.replaceAllConfirmVisible(), 3000);
    QCOMPARE(search.replaceAllCount(), 40000);

    search.confirmReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(search.replaceAllRunning() && document.isModified(), 2000);
    search.cancelReplaceAllRun();
    QVERIFY(!search.replaceAllRunning());
    QVERIFY(!document.isEditGroupActive());
    QCOMPARE(document.text(), original);
    QVERIFY(!document.isModified());
    QVERIFY(!document.canUndo());
}

void TestMnemora::searchControllerAsyncScanAndCancel()
{
    const QString needleText = QStringLiteral("needle ").repeated(1200000);
    TextDocument document;
    QVERIFY(document.loadSynthetic(needleText));
    SearchController search(&document);
    search.openFind();
    search.setQuery(QStringLiteral("needle"));
    QVERIFY(search.scanning());

    int loopTicks = 0;
    QTimer ticker;
    ticker.setInterval(0);
    QObject::connect(&ticker, &QTimer::timeout, [&loopTicks] { ++loopTicks; });
    ticker.start();
    search.requestReplaceAll();
    QTRY_VERIFY_WITH_TIMEOUT(search.replaceAllConfirmVisible(), 10000);
    QVERIFY(loopTicks > 0);
    QVERIFY(!search.scanning());
    QCOMPARE(search.replaceAllCount(), 1200000);
    search.cancelReplaceAll();
    ticker.stop();

    QTimer::singleShot(1, [&search] {
        if (search.scanning())
            search.setQuery(QStringLiteral("nothing"));
    });
    search.setQuery(QStringLiteral("nothing"));
    QCOMPARE(search.query(), QStringLiteral("nothing"));
    QTRY_VERIFY_WITH_TIMEOUT(!search.scanning(), 3000);
    QCOMPARE(search.matchCount(), 0);
    QVERIFY(!search.replaceAllConfirmVisible());
}

void TestMnemora::appControllerDocumentFacts()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cppPath = dir.filePath(QStringLiteral("hello.cpp"));
    QVERIFY(writeTextFile(cppPath, QByteArray("int x;\n")));
    const QString unknownPath = dir.filePath(QStringLiteral("plain.unknown"));
    QVERIFY(writeTextFile(unknownPath, QByteArray("hello\n")));
    const QString scriptPath = dir.filePath(QStringLiteral("runme"));
    QVERIFY(writeTextFile(scriptPath, QByteArray("#!/usr/bin/env python3\nprint(1)\n")));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFile(cppPath);
    QVERIFY(controller.editorOpen());
    QCOMPARE(controller.languageId(), QStringLiteral("cpp"));
    QVERIFY(controller.highlightingEnabled());
    QCOMPARE(controller.fileSizeBytes(), qint64(7));

    QVERIFY(writeTextFile(cppPath, QByteArray("int x;\nint y;\n")));
    QVERIFY(controller.reloadDocument());
    QCOMPARE(controller.fileSizeBytes(), qint64(14));
    QCOMPARE(controller.document()->lineCount(), 3);

    controller.document()->edit(controller.document()->length(), 0, QStringLiteral("// end\n"));
    QCOMPARE(controller.saveDocument(), 0);
    QCOMPARE(controller.fileSizeBytes(), QFileInfo(cppPath).size());
    QCOMPARE(controller.fileSizeBytes(), qint64(21));

    controller.selectFile(unknownPath);
    QCOMPARE(controller.languageId(), QStringLiteral("plain"));
    QVERIFY(!controller.highlightingEnabled());

    controller.selectFile(scriptPath);
    QCOMPARE(controller.languageId(), QStringLiteral("python"));
    QVERIFY(controller.highlightingEnabled());

    const QString largePath = dir.filePath(QStringLiteral("large.cpp"));
    QByteArray largeData(static_cast<qsizetype>(TextDocument::LargeFileThresholdBytes) + 1,
                         'a');
    QVERIFY(writeBytes(largePath, largeData));
    controller.selectFile(largePath);
    QVERIFY(controller.editorOpen());
    QVERIFY(controller.document()->isLargeFileMode());
    QCOMPARE(controller.languageId(), QStringLiteral("cpp"));
    QVERIFY(!controller.highlightingEnabled());
    QVERIFY(!controller.largeFileHighlighting());
    QCOMPARE(controller.fileSizeBytes(), static_cast<qint64>(largeData.size()));
    controller.toggleLargeFileHighlighting();
    QVERIFY(controller.largeFileHighlighting());
    QVERIFY(controller.highlightingEnabled());
    controller.toggleLargeFileHighlighting();
    QVERIFY(!controller.largeFileHighlighting());
    QVERIFY(!controller.highlightingEnabled());
}

void TestMnemora::editorItemRevealSelectionAndCharacters()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("abc\n😀x")));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(500, 300));

    editor.revealRange(0, 3, false);
    QCOMPARE(editor.selectedText(), QStringLiteral("abc"));
    QCOMPARE(editor.selectionLength(), 3);
    QCOMPARE(editor.selectionCharacters(), 3);

    editor.revealRange(4, 2, false);
    QCOMPARE(editor.selectedText(), QStringLiteral("😀"));
    QCOMPARE(editor.selectionLength(), 2);
    QCOMPARE(editor.selectionCharacters(), 1);

    editor.revealRange(4, 3, false);
    QCOMPARE(editor.selectedText(), QStringLiteral("😀x"));
    QCOMPARE(editor.selectionCharacters(), 2);

    editor.revealRange(0, 0, false);
    QVERIFY(editor.selectedText().isEmpty());
    QCOMPARE(editor.selectionLength(), 0);
    QCOMPARE(editor.selectionCharacters(), 0);

    editor.setLanguageId(QStringLiteral("cpp"));
    QCOMPARE(editor.languageId(), QStringLiteral("cpp"));
    QVariantMap colors;
    colors.insert(QStringLiteral("keyword"), QColor(QStringLiteral("#123456")));
    editor.setSyntaxColors(colors);
    QCOMPARE(editor.syntaxColors().value(QStringLiteral("keyword")).value<QColor>(),
             QColor(QStringLiteral("#123456")));

    SearchController search(&document);
    editor.setSearch(&search);
    QCOMPARE(editor.search(), &search);
}

void TestMnemora::editorWrappedCursorRowAtHalfWidth()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral(
        "Секция с текстом для проверки перехода по заголовку и embed-фрагмента.\n")));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(300, 300));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(true);
    editor.setLineNumbersVisible(false);

    QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixedFont.setStyleHint(QFont::Monospace);
    fixedFont.setPixelSize(12);
    const QFontMetricsF fixedMetrics(fixedFont);
    const qreal lineHeight = std::ceil(fixedMetrics.height() * 1.25);
    const qreal leftPadding = qMax<qreal>(20.0, 12.0 * 1.75);
    const QPointF secondRowStart(leftPadding + 1.0,
                                 16.0 + lineHeight + lineHeight / 2.0);
    QMouseEvent press(QEvent::MouseButtonPress, secondRowStart, secondRowStart,
                      secondRowStart, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, secondRowStart, secondRowStart,
                        secondRowStart, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &release);

    QCOMPARE(editor.cursorLine(), 1);
    QVERIFY(editor.cursorColumn() > 1);
    const QRectF caretRect =
        static_cast<QQuickItem &>(editor).inputMethodQuery(Qt::ImCursorRectangle)
            .toRectF();
    const qreal caretTop = caretRect.top();
    QVERIFY2(caretTop >= 16.0 + lineHeight - 0.5,
             qPrintable(QStringLiteral("caret row top: %1").arg(caretTop)));
    QVERIFY2(caretTop <= 16.0 + lineHeight + 0.5,
             qPrintable(QStringLiteral("caret row top: %1").arg(caretTop)));
    QVERIFY2(std::abs(caretRect.height() - lineHeight) <= 0.5,
             qPrintable(QStringLiteral("caret height: %1").arg(caretRect.height())));

    QVERIFY(document.loadSynthetic(QStringLiteral(
        "intro\n\nСекция с текстом для проверки перехода по заголовку и embed-фрагмента.\n")));
    editor.setPreviewEnabled(true);
    editor.setScrollY(0.0);
    const QPointF renderedSecondRow(leftPadding - 1.0,
                                    16.0 + 3.0 * lineHeight + lineHeight / 2.0);
    QMouseEvent renderedPress(QEvent::MouseButtonPress, renderedSecondRow, renderedSecondRow,
                              renderedSecondRow, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &renderedPress);
    QMouseEvent renderedRelease(QEvent::MouseButtonRelease, renderedSecondRow, renderedSecondRow,
                                renderedSecondRow, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &renderedRelease);
    QCOMPARE(editor.cursorLine(), 3);
    QVERIFY(editor.cursorColumn() > 1);
    QVERIFY(editor.cursorColumn() < document.lineText(2).size());
    const QRectF renderedCaretRect =
        static_cast<QQuickItem &>(editor).inputMethodQuery(Qt::ImCursorRectangle).toRectF();
    QVERIFY2(std::abs(renderedCaretRect.top() - (16.0 + 3.0 * lineHeight)) <= 0.5,
             qPrintable(QStringLiteral("rendered caret top: %1").arg(renderedCaretRect.top())));
    QVERIFY2(renderedCaretRect.left() <= leftPadding + 1.0,
             qPrintable(QStringLiteral("rendered caret left: %1").arg(renderedCaretRect.left())));
}

void TestMnemora::settingsGeometryPersist()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("config/settings.json"));

    Settings settings(path);
    QCOMPARE(settings.windowWidth(), 0);
    QCOMPARE(settings.windowHeight(), 0);
    QCOMPARE(settings.sidebarWidth(), 0);

    settings.saveWindowGeometry(120, 80, 1024, 700);
    settings.saveSidebarWidth(310);
    QCOMPARE(settings.windowX(), 120);
    QCOMPARE(settings.windowY(), 80);
    QCOMPARE(settings.windowWidth(), 1024);
    QCOMPARE(settings.windowHeight(), 700);
    QCOMPARE(settings.sidebarWidth(), 310);

    Settings reloaded(path);
    QCOMPARE(reloaded.windowX(), 120);
    QCOMPARE(reloaded.windowY(), 80);
    QCOMPARE(reloaded.windowWidth(), 1024);
    QCOMPARE(reloaded.windowHeight(), 700);
    QCOMPARE(reloaded.sidebarWidth(), 310);

    reloaded.saveSidebarWidth(10);
    QCOMPARE(reloaded.sidebarWidth(), 140);
    reloaded.saveSidebarWidth(2000);
    QCOMPARE(reloaded.sidebarWidth(), 800);
    QCOMPARE(reloaded.textScale(), 1.0);
    QVERIFY(reloaded.showLineNumbersMarkdown());
    QVERIFY(reloaded.showLineNumbersCode());
    QVERIFY(reloaded.markdownPreviewDefault());
    reloaded.zoomIn();
    QCOMPARE(reloaded.textScale(), 1.1);
    reloaded.setShowLineNumbersMarkdown(false);
    reloaded.setShowLineNumbersCode(false);
    reloaded.setMarkdownPreviewDefault(false);
    Settings preferences(path);
    QCOMPARE(preferences.textScale(), 1.1);
    QVERIFY(!preferences.showLineNumbersMarkdown());
    QVERIFY(!preferences.showLineNumbersCode());
    QVERIFY(!preferences.markdownPreviewDefault());
    preferences.setTextScale(9.0);
    QCOMPARE(preferences.textScale(), 2.0);
    preferences.resetZoom();
    QCOMPARE(preferences.textScale(), 1.0);
    Theme zoomTheme(dir.filePath(QStringLiteral("missing-theme.json")));
    zoomTheme.setTextScale(1.5);
    QCOMPARE(zoomTheme.textSize(), 18);
    zoomTheme.setTextScale(5.0);
    QCOMPARE(zoomTheme.textScale(), 2.0);
}

void TestMnemora::vaultTreeFilteringAndExpanding()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/.git")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/.obsidian")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/.mnemora")));
    QVERIFY(writeBytes(root + QStringLiteral("/b.md"), QByteArray("b\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/a.cpp"), QByteArray("int a;\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/pic.png"), QByteArray("png")));
    QVERIFY(writeBytes(root + QStringLiteral("/.hidden"), QByteArray("h\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/sub/z.txt"), QByteArray("z\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/.git/config"), QByteArray("git")));
    QVERIFY(writeBytes(dir.filePath(QStringLiteral("outside.txt")), QByteArray("out\n")));
    QVERIFY(QFile::link(dir.filePath(QStringLiteral("outside.txt")),
                        root + QStringLiteral("/link-out.txt")));
    QVERIFY(QFile::link(root + QStringLiteral("/a.cpp"), root + QStringLiteral("/link-in.txt")));

    VaultController vault;
    QVERIFY(vault.open(root));
    QCOMPARE(vault.rootName(), QStringLiteral("vault"));
    VaultTreeModel *model = vault.tree();

    QCOMPARE(model->rowCount(), 5);
    QCOMPARE(model->index(0).data(VaultTreeModel::NameRole).toString(), QStringLiteral("sub"));
    QVERIFY(model->index(0).data(VaultTreeModel::IsDirRole).toBool());
    QCOMPARE(model->index(1).data(VaultTreeModel::NameRole).toString(), QStringLiteral("a.cpp"));
    QCOMPARE(model->index(2).data(VaultTreeModel::NameRole).toString(), QStringLiteral("b.md"));
    QCOMPARE(model->index(3).data(VaultTreeModel::NameRole).toString(), QStringLiteral("link-in.txt"));
    QVERIFY(model->index(3).data(VaultTreeModel::SymlinkRole).toBool());
    QCOMPARE(model->index(4).data(VaultTreeModel::NameRole).toString(), QStringLiteral("pic.png"));
    QCOMPARE(model->index(0).data(VaultTreeModel::DepthRole).toInt(), 0);

    vault.toggleDir(QStringLiteral("sub"));
    QCOMPARE(model->rowCount(), 6);
    QCOMPARE(model->index(1).data(VaultTreeModel::NameRole).toString(), QStringLiteral("z.txt"));
    QCOMPARE(model->index(1).data(VaultTreeModel::DepthRole).toInt(), 1);
    QVERIFY(model->index(0).data(VaultTreeModel::ExpandedRole).toBool());

    vault.toggleHidden();
    QVERIFY(vault.showHidden());
    bool foundHidden = false;
    bool foundImage = false;
    for (int row = 0; row < model->rowCount(); ++row) {
        const QString name = model->index(row).data(VaultTreeModel::NameRole).toString();
        if (name == QStringLiteral(".hidden"))
            foundHidden = true;
        if (name == QStringLiteral("pic.png"))
            foundImage = true;
        QVERIFY(name != QStringLiteral(".git"));
        QVERIFY(name != QStringLiteral(".obsidian"));
        QVERIFY(name != QStringLiteral(".mnemora"));
        QVERIFY(name != QStringLiteral("link-out.txt"));
    }
    QVERIFY(foundHidden);
    QVERIFY(foundImage);

    vault.toggleDir(QStringLiteral("sub"));
    QCOMPARE(model->rowCount(), 6);
    QVERIFY(!model->index(0).data(VaultTreeModel::ExpandedRole).toBool());
}

void TestMnemora::vaultOperationsAndConflicts()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/docs/inner")));
    QVERIFY(writeBytes(root + QStringLiteral("/note.md"), QByteArray("note\n")));

    VaultController vault;
    QVERIFY(vault.open(root));
    QSignalSpy errorSpy(&vault, &VaultController::errorOccurred);

    QCOMPARE(vault.createFile(QString(), QStringLiteral("new.txt")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/new.txt")));
    QCOMPARE(vault.selectedRelPath(), QStringLiteral("new.txt"));
    QCOMPARE(vault.createFolder(QString(), QStringLiteral("extra")), 0);
    QVERIFY(QDir(root + QStringLiteral("/extra")).exists());
    QCOMPARE(vault.createFile(QStringLiteral("extra"), QStringLiteral("empty.txt")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/extra/empty.txt")));

    QCOMPARE(vault.createFile(QString(), QStringLiteral("new.txt")), 2);
    QVERIFY(errorSpy.count() > 0);
    QCOMPARE(vault.createFile(QString(), QStringLiteral("bad/name")), 2);
    QCOMPARE(vault.createFile(QString(), QStringLiteral("..")), 2);
    QCOMPARE(vault.createFile(QString(), QStringLiteral("  ")), 2);

    QCOMPARE(vault.renameItem(QStringLiteral("new.txt"), QStringLiteral("renamed.txt")), 0);
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/new.txt")));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/renamed.txt")));
    QCOMPARE(vault.renameItem(QStringLiteral("note.md"), QStringLiteral("renamed.txt")), 2);

    QCOMPARE(vault.duplicateItem(QStringLiteral("renamed.txt")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/renamed copy.txt")));
    QCOMPARE(vault.duplicateItem(QStringLiteral("renamed.txt")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/renamed copy 2.txt")));

    vault.copyItem(QStringLiteral("renamed.txt"));
    QVERIFY(vault.hasClipboard());
    QVERIFY(!vault.clipboardIsCut());
    QCOMPARE(vault.pasteInto(QStringLiteral("docs")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/docs/renamed.txt")));

    QCOMPARE(vault.pasteInto(QStringLiteral("docs")), 1);
    QVERIFY(vault.conflictActive());
    QCOMPARE(vault.conflictName(), QStringLiteral("renamed.txt"));
    QCOMPARE(vault.conflictSuggestedName(), QStringLiteral("renamed (2).txt"));
    QCOMPARE(vault.resolveConflict(2, QStringLiteral("custom.txt")), 0);
    QVERIFY(!vault.conflictActive());
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/docs/custom.txt")));

    vault.cutItem(QStringLiteral("renamed.txt"));
    QVERIFY(vault.clipboardIsCut());
    QCOMPARE(vault.pasteInto(QStringLiteral("docs")), 1);
    QVERIFY(vault.conflictActive());
    QCOMPARE(vault.resolveConflict(1), 0);
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/renamed.txt")));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/docs/renamed.txt")));
    QVERIFY(!vault.hasClipboard());

    QCOMPARE(vault.moveItem(QStringLiteral("docs"), QStringLiteral("docs/inner")), 2);
    QCOMPARE(vault.moveItem(QStringLiteral("docs"), QStringLiteral("docs")), 2);
    QCOMPARE(vault.moveItem(QStringLiteral("renamed copy.txt"), QStringLiteral("docs")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/docs/renamed copy.txt")));
    QCOMPARE(vault.moveItem(QStringLiteral("renamed copy 2.txt"), QString()), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/renamed copy 2.txt")));

    QCOMPARE(vault.createFolder(QString(), QStringLiteral("extra")), 2);
}

void TestMnemora::vaultImportAndFolderChoices()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/docs/inner")));
    QVERIFY(writeBytes(root + QStringLiteral("/existing.md"), QByteArray("old\n")));

    const QString outside = dir.filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(outside + QStringLiteral("/folder/sub")));
    QVERIFY(writeBytes(outside + QStringLiteral("/src.md"), QByteArray("new-src\n")));
    QVERIFY(writeBytes(outside + QStringLiteral("/existing.md"), QByteArray("new-existing\n")));
    QVERIFY(writeBytes(outside + QStringLiteral("/folder/child.txt"), QByteArray("child\n")));
    QVERIFY(writeBytes(outside + QStringLiteral("/folder/sub/deep.txt"), QByteArray("deep\n")));

    VaultController vault;
    QVERIFY(vault.open(root));

    QVariantList urls;
    urls << QUrl::fromLocalFile(outside + QStringLiteral("/src.md"))
         << QUrl::fromLocalFile(outside + QStringLiteral("/existing.md"))
         << QUrl::fromLocalFile(outside + QStringLiteral("/folder"));
    QCOMPARE(vault.importUrls(urls, QString()), 1);
    QVERIFY(vault.conflictActive());
    QCOMPARE(vault.conflictName(), QStringLiteral("existing.md"));

    QCOMPARE(vault.resolveConflict(2, QStringLiteral("existing-copy.md")), 0);
    QVERIFY(!vault.conflictActive());
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/src.md")));
    QCOMPARE(readBytes(root + QStringLiteral("/existing.md")), QByteArray("old\n"));
    QCOMPARE(readBytes(root + QStringLiteral("/existing-copy.md")), QByteArray("new-existing\n"));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/folder/child.txt")));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/folder/sub/deep.txt")));

    QVariantList sameFolder;
    sameFolder << QUrl::fromLocalFile(root + QStringLiteral("/src.md"));
    QCOMPARE(vault.importUrls(sameFolder, QString()), 0);
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/src (2).md")));

    QVariantList inner;
    inner << QUrl::fromLocalFile(outside + QStringLiteral("/src.md"));
    QCOMPARE(vault.importUrls(inner, QStringLiteral("docs")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/docs/src.md")));

    const QVariantList choices = vault.folderChoices(QStringLiteral("docs"));
    QStringList rels;
    for (const QVariant &choice : choices)
        rels << choice.toMap().value(QStringLiteral("relPath")).toString();
    QVERIFY(rels.contains(QString()));
    QVERIFY(rels.contains(QStringLiteral("folder")));
    QVERIFY(rels.contains(QStringLiteral("folder/sub")));
    QVERIFY(!rels.contains(QStringLiteral("docs")));
    QVERIFY(!rels.contains(QStringLiteral("docs/inner")));
}

void TestMnemora::vaultRenameMoveUpdatesOpenDocument()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/sub")));
    QVERIFY(writeBytes(root + QStringLiteral("/sub/note.md"), QByteArray("one\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/other.md"), QByteArray("two\n")));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFolder(root);
    QVERIFY(controller.vaultOpen());
    QVERIFY(!controller.editorOpen());
    VaultController *vault = controller.vault();
    QCOMPARE(controller.openVaultFile(QStringLiteral("sub/note.md")), 0);
    QVERIFY(controller.editorOpen());
    QCOMPARE(controller.selectedKind(), QStringLiteral("folder"));

    const QString oldPath = QDir::cleanPath(controller.document()->filePath());
    QCOMPARE(oldPath, QDir::cleanPath(root + QStringLiteral("/sub/note.md")));
    vault->selectItem(QStringLiteral("sub/note.md"));
    QCOMPARE(vault->renameItem(QStringLiteral("sub"), QStringLiteral("top")), 0);
    const QString newPath = QDir::cleanPath(controller.document()->filePath());
    QCOMPARE(newPath, QDir::cleanPath(root + QStringLiteral("/top/note.md")));
    QVERIFY(controller.editorOpen());

    controller.document()->edit(controller.document()->length(), 0, QStringLiteral("saved\n"));
    QCOMPARE(controller.saveDocument(), 0);
    QCOMPARE(readBytes(root + QStringLiteral("/top/note.md")), QByteArray("one\nsaved\n"));

    QCOMPARE(vault->createFolder(QString(), QStringLiteral("dest")), 0);
    QCOMPARE(vault->moveItem(QStringLiteral("top/note.md"), QStringLiteral("dest")), 0);
    QCOMPARE(QDir::cleanPath(controller.document()->filePath()),
             QDir::cleanPath(root + QStringLiteral("/dest/note.md")));
    QVERIFY(controller.editorOpen());

    controller.document()->edit(controller.document()->length(), 0, QStringLiteral("dirty\n"));
    QCOMPARE(controller.openVaultFile(QStringLiteral("other.md")), 1);
    QVERIFY(controller.pendingVaultOpen());
    QCOMPARE(controller.discardPendingVaultFile(), 0);
    QVERIFY(!controller.pendingVaultOpen());
    QCOMPARE(QDir::cleanPath(controller.document()->filePath()),
             QDir::cleanPath(root + QStringLiteral("/other.md")));
    QCOMPARE(controller.document()->text(), QStringLiteral("two\n"));

    controller.goHome();
    QVERIFY(!controller.vaultOpen());
    QVERIFY(!controller.vault()->isOpen());
    QVERIFY(!controller.editorOpen());
    QVERIFY(!controller.hasSelection());
}

void TestMnemora::vaultWatcherAndDeleteBehavior()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root));
    QVERIFY(writeBytes(root + QStringLiteral("/file.md"), QByteArray("main\n")));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFolder(root);
    VaultController *vault = controller.vault();

    QVERIFY(writeBytes(root + QStringLiteral("/fresh.md"), QByteArray("fresh\n")));
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (int row = 0; row < vault->tree()->rowCount(); ++row) {
            if (vault->tree()->relPathAt(row) == QStringLiteral("fresh.md"))
                return true;
        }
        return false;
    }(), 4000);

    QVERIFY(QFile::remove(root + QStringLiteral("/fresh.md")));
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (int row = 0; row < vault->tree()->rowCount(); ++row) {
            if (vault->tree()->relPathAt(row) == QStringLiteral("fresh.md"))
                return false;
        }
        return true;
    }(), 4000);

    QCOMPARE(controller.openVaultFile(QStringLiteral("file.md")), 0);
    controller.document()->edit(0, 0, QStringLiteral("x"));
    QVERIFY(controller.editorModified());

    qputenv("MNEMORA_TRASH_DISABLED", "1");
    QCOMPARE(vault->removeItem(QStringLiteral("file.md")), 1);
    QVERIFY(vault->pendingDeleteActive());
    QCOMPARE(vault->pendingDeleteName(), QStringLiteral("file.md"));
    QCOMPARE(vault->confirmPermanentDelete(), 0);
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/file.md")));
    QVERIFY(controller.editorOpen());
    QVERIFY(controller.editorModified());
    QCOMPARE(controller.externalState(), 2);

    controller.closeVaultFile();
    QVERIFY(!controller.editorOpen());

    QVERIFY(writeBytes(root + QStringLiteral("/other.md"), QByteArray("other\n")));
    vault->refresh();
    QCOMPARE(controller.openVaultFile(QStringLiteral("other.md")), 0);
    QVERIFY(controller.editorOpen());
    QCOMPARE(vault->removeItem(QStringLiteral("other.md")), 1);
    vault->cancelDelete();
    QVERIFY(!vault->pendingDeleteActive());
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/other.md")));
    QCOMPARE(vault->removeItem(QStringLiteral("other.md")), 1);
    QCOMPARE(vault->confirmPermanentDelete(), 0);
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/other.md")));
    QVERIFY(!controller.editorOpen());
    qunsetenv("MNEMORA_TRASH_DISABLED");
}

namespace {

bool hasRunStyle(const QVector<MarkdownRun> &runs, const QString &text, quint32 styleMask)
{
    for (const MarkdownRun &run : runs) {
        if (run.text.contains(text) && (run.style & styleMask) == styleMask)
            return true;
    }
    return false;
}

const MarkdownRun *findRun(const QVector<MarkdownRun> &runs, const QString &text)
{
    for (const MarkdownRun &run : runs) {
        if (run.text == text || run.text.contains(text))
            return &run;
    }
    return nullptr;
}

const MarkdownBlock *findBlock(const MarkdownPreview &preview, MarkdownBlockKind kind)
{
    for (int i = 0; i < preview.blockCount(); ++i) {
        if (preview.block(i).kind == kind)
            return &preview.block(i);
    }
    return nullptr;
}

} // namespace

void TestMnemora::markdownPreviewGfmAndExtensions()
{
    const QString markdown = QStringLiteral(
        "---\n"
        "title: Test\n"
        "tags: [a, b]\n"
        "---\n"
        "\n"
        "# Heading\n"
        "\n"
        "Hello **bold** *it* ~~del~~ `code` [link](https://x.y) ![alt](img.png) [[Note|Alias]] #tag\n"
        "\n"
        "> [!warning] Careful\n"
        "> quoted **text**\n"
        "\n"
        "- [x] done\n"
        "- [ ] todo\n"
        "  1. one\n"
        "  2. two\n"
        "\n"
        "| A | B |\n"
        "| :- | -: |\n"
        "| x | y |\n"
        "\n"
        "```cpp\n"
        "int x = 1;\n"
        "```\n"
        "\n"
        "<div class=\"x\">hi <b>bold</b> <a href=\"https://example.com\">link</a></div>\n");

    TextDocument document;
    QVERIFY(document.loadSynthetic(markdown));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    QVERIFY(preview.hasData());

    const MarkdownBlock *front = findBlock(preview, MarkdownBlockKind::Frontmatter);
    QVERIFY(front);
    QCOMPARE(front->startLine, 0);
    QCOMPARE(front->endLine, 3);
    QVERIFY(!front->alwaysRaw);
    QVERIFY(preview.line(0).runs.isEmpty());
    QVERIFY(hasRunStyle(preview.line(1).runs, QStringLiteral("title"), MdStyleMuted));
    QVERIFY(hasRunStyle(preview.line(1).runs, QStringLiteral("Test"), 0));
    QCOMPARE(front->frontmatterProperties.size(), 2);
    QCOMPARE(front->frontmatterProperties.at(0).key, QStringLiteral("title"));
    QCOMPARE(front->frontmatterProperties.at(0).value, QStringLiteral("Test"));
    QCOMPARE(front->frontmatterProperties.at(1).key, QStringLiteral("tags"));
    QCOMPARE(front->frontmatterProperties.at(1).listValues,
             QStringList({QStringLiteral("a"), QStringLiteral("b")}));

    QCOMPARE(preview.line(5).headingLevel, 1);
    QVERIFY(hasRunStyle(preview.line(5).runs, QStringLiteral("Heading"), 0));
    QVERIFY(!findRun(preview.line(5).runs, QStringLiteral("#")));

    const QVector<MarkdownRun> &inlineRuns = preview.line(7).runs;
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("bold"), MdStyleBold));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("it"), MdStyleItalic));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("del"), MdStyleStrike));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("code"), MdStyleCode));
    const MarkdownRun *link = findRun(inlineRuns, QStringLiteral("link"));
    QVERIFY(link);
    QVERIFY(link->style & MdStyleLink);
    QCOMPARE(link->url, QStringLiteral("https://x.y"));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("alt"), MdStyleImage));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("Alias"), MdStyleWiki));
    QVERIFY(hasRunStyle(inlineRuns, QStringLiteral("#tag"), MdStyleTag));

    const MarkdownBlock *callout = findBlock(preview, MarkdownBlockKind::Callout);
    QVERIFY(callout);
    QCOMPARE(callout->calloutType, QStringLiteral("warning"));
    QCOMPARE(callout->calloutTitle, QStringLiteral("Careful"));
    QCOMPARE(callout->calloutColor, int(MdColorYellow));
    QCOMPARE(preview.line(9).runs.size(), 1);
    QCOMPARE(preview.line(9).runs.first().text, QStringLiteral("Careful"));
    QVERIFY(hasRunStyle(preview.line(10).runs, QStringLiteral("text"), MdStyleBold));

    QVERIFY(preview.line(12).task);
    QVERIFY(preview.line(12).taskChecked);
    QCOMPARE(preview.line(12).checkboxColumn, 2);
    QVERIFY(hasRunStyle(preview.line(12).runs, QStringLiteral("done"), 0));
    QVERIFY(preview.line(13).task);
    QVERIFY(!preview.line(13).taskChecked);
    QCOMPARE(preview.line(13).checkboxColumn, 2);
    QCOMPARE(preview.line(13).indentChars, 0);
    QVERIFY(preview.line(14).indentChars >= 2);
    QVERIFY(hasRunStyle(preview.line(14).runs, QStringLiteral("1."), MdStyleMuted));
    QVERIFY(hasRunStyle(preview.line(14).runs, QStringLiteral("one"), 0));
    QVERIFY(preview.line(15).runs.first().text.startsWith(QStringLiteral("2.")));

    const MarkdownBlock *table = findBlock(preview, MarkdownBlockKind::Table);
    QVERIFY(table);
    QCOMPARE(table->tableAligns.size(), 2);
    QCOMPARE(table->tableAligns.at(0), 0);
    QCOMPARE(table->tableAligns.at(1), 2);
    QVERIFY(preview.line(17).tableHeader);
    QCOMPARE(preview.line(17).tableCells.size(), 2);
    QCOMPARE(preview.line(17).tableCells.at(0).first().text, QStringLiteral("A"));
    QCOMPARE(preview.line(17).tableCells.at(0).first().sourceStart, 2);
    QCOMPARE(preview.line(17).tableCells.at(0).first().sourceEnd, 3);
    QCOMPARE(preview.line(17).tableCells.at(1).first().sourceStart, 6);
    QCOMPARE(preview.line(17).tableCells.at(1).first().sourceEnd, 7);
    QVERIFY(preview.line(18).tableSeparator);
    QCOMPARE(preview.line(19).tableCells.at(1).first().text, QStringLiteral("y"));
    QCOMPARE(preview.line(19).tableCells.at(1).first().sourceStart, 6);
    QVERIFY(table->tableWidths.at(0) >= 1);

    const MarkdownBlock *code = findBlock(preview, MarkdownBlockKind::CodeBlock);
    QVERIFY(code);
    QCOMPARE(code->codeLanguage, QStringLiteral("cpp"));
    QCOMPARE(code->startLine, 21);
    QCOMPARE(code->endLine, 23);
    QCOMPARE(preview.line(21).runs.first().text, QStringLiteral("C++"));
    QVERIFY(!preview.activeBlocks(0, 0, 0, false).contains(preview.blockForLine(0)));
    QVERIFY(preview.activeBlocks(1, 1, 1, false).contains(preview.blockForLine(1)));
    bool typeFound = false;
    QString codeLineText;
    for (const MarkdownRun &run : preview.line(22).runs) {
        codeLineText += run.text;
        if (run.text.contains(QStringLiteral("int")) && run.tokenKind == int(TokenKind::Type))
            typeFound = true;
    }
    QVERIFY(typeFound);
    QCOMPARE(codeLineText, QStringLiteral("int x = 1;"));

    const MarkdownBlock *html = findBlock(preview, MarkdownBlockKind::HtmlBlock);
    QVERIFY(html);
    const QVector<MarkdownRun> &htmlRuns = preview.line(25).runs;
    QVERIFY(hasRunStyle(htmlRuns, QStringLiteral("bold"), MdStyleBold));
    const MarkdownRun *htmlLink = findRun(htmlRuns, QStringLiteral("link"));
    QVERIFY(htmlLink);
    QVERIFY(htmlLink->style & MdStyleLink);
    QCOMPARE(htmlLink->url, QStringLiteral("https://example.com"));
    QVERIFY(!findRun(htmlRuns, QStringLiteral("<div")));

    QSet<int> active = preview.activeBlocks(7, 7, 7, false);
    QVERIFY(active.contains(preview.blockForLine(7)));
    QVERIFY(!active.contains(preview.blockForLine(5)));
    active = preview.activeBlocks(7, 5, 7, true);
    QVERIFY(active.contains(preview.blockForLine(7)));
    QVERIFY(active.contains(preview.blockForLine(5)));
    bool checked = false;
    QCOMPARE(preview.taskToggleColumn(12, &checked), 3);
    QVERIFY(checked);
}

void TestMnemora::markdownPreviewSafetyAndFrontmatter()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral(
        "<script>alert(1)</script>after <img src=x>\n"
        "<span style=\"color: #ff0000; background-color: #000000; font-weight: bold; text-decoration: underline\">red</span> "
        "<a href=\"javascript:alert(1)\">bad</a> <a href=\"https://ok\">good</a>\n"
        "<div style=\"text-align: center\">center</div>\n"
        "<a href=\"&#x6a;avascript:alert(1)\">entity</a> <a href=\" VBSCRIPT:msgbox(1)\">vb</a> "
        "<a href=\"data:text/html,hi\">data</a> <a href=\"https://good\" onclick=\"evil()\">click</a>\n"
        "\n"
        "<iframe src=\"https://evil\">dropped</iframe>afteriframe "
        "<span style=\"background-color: url(javascript:alert(1)); color: rgb(1,2,3)\">plain</span>\n")));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    const QVector<MarkdownRun> &line0 = preview.line(0).runs;
    QVERIFY(!findRun(line0, QStringLiteral("alert")));
    QVERIFY(hasRunStyle(line0, QStringLiteral("after"), 0));
    const QVector<MarkdownRun> &line1 = preview.line(1).runs;
    const MarkdownRun *red = findRun(line1, QStringLiteral("red"));
    QVERIFY(red);
    QVERIFY(red->style & MdStyleBold);
    QVERIFY(red->style & MdStyleUnderline);
    QCOMPARE(red->customColor, QColor(QStringLiteral("#ff0000")));
    QCOMPARE(red->background, QColor(QStringLiteral("#000000")));
    const MarkdownRun *bad = findRun(line1, QStringLiteral("bad"));
    QVERIFY(bad);
    QVERIFY(!(bad->style & MdStyleLink));
    QVERIFY(bad->url.isEmpty());
    const MarkdownRun *good = findRun(line1, QStringLiteral("good"));
    QVERIFY(good);
    QVERIFY(good->style & MdStyleLink);
    QCOMPARE(good->url, QStringLiteral("https://ok"));
    QCOMPARE(preview.line(2).align, 1);

    const QVector<MarkdownRun> &line3 = preview.line(3).runs;
    for (const QString &label : {QStringLiteral("entity"), QStringLiteral("vb"), QStringLiteral("data")}) {
        const MarkdownRun *run = findRun(line3, label);
        QVERIFY(run);
        QVERIFY(!(run->style & MdStyleLink));
        QVERIFY(run->url.isEmpty());
    }
    const MarkdownRun *click = findRun(line3, QStringLiteral("click"));
    QVERIFY(click);
    QVERIFY(click->style & MdStyleLink);
    QCOMPARE(click->url, QStringLiteral("https://good"));
    const QVector<MarkdownRun> &line5 = preview.line(5).runs;
    QVERIFY(!findRun(line5, QStringLiteral("dropped")));
    QVERIFY(findRun(line5, QStringLiteral("afteriframe")));
    const MarkdownRun *plain = findRun(line5, QStringLiteral("plain"));
    QVERIFY(plain);
    QVERIFY(!plain->customColor.isValid());
    QVERIFY(!plain->background.isValid());

    QVERIFY(document.loadSynthetic(QStringLiteral("---\nnot yaml\n---\nafter\n")));
    preview.parse();
    const MarkdownBlock *front = findBlock(preview, MarkdownBlockKind::Frontmatter);
    QVERIFY(front);
    QVERIFY(front->alwaysRaw);
    QVERIFY(preview.line(1).runs.isEmpty());

    QVERIFY(document.loadSynthetic(QStringLiteral("---\nkey: value\nmore: yes")));
    preview.parse();
    front = findBlock(preview, MarkdownBlockKind::Frontmatter);
    QVERIFY(front);
    QVERIFY(front->alwaysRaw);
    QCOMPARE(preview.blockForLine(1), preview.blockForLine(2));
}

void TestMnemora::markdownPreviewEditorAndModes()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("- [ ] task\n\nsecond\n")));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    QVERIFY(preview.hasData());
    QVERIFY(preview.line(0).task);

    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(560, 300));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(true);
    QKeyEvent toEnd(QEvent::KeyPress, Qt::Key_End, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &toEnd);

    QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixedFont.setStyleHint(QFont::Monospace);
    fixedFont.setPixelSize(12);
    const QFontMetricsF fixedMetrics(fixedFont);
    const qreal checkPointX = 4.0 + 3.0 * fixedMetrics.averageCharWidth() + 28.0
                              + 1.5 * fixedMetrics.averageCharWidth();
    const qreal checkPointY = 16.0 + std::ceil(fixedMetrics.height() * 1.25) / 2.0;
    const QPointF checkPoint(checkPointX, checkPointY);
    const auto clickAt = [&editor](const QPointF &point) {
        QMouseEvent press(QEvent::MouseButtonPress, point, point, point, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, point, point, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &release);
    };
    clickAt(checkPoint);
    QCOMPARE(document.text(), QStringLiteral("- [x] task\n\nsecond\n"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), QStringLiteral("- [ ] task\n\nsecond\n"));

    QKeyEvent toEnd2(QEvent::KeyPress, Qt::Key_End, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &toEnd2);
    editor.setPreviewEnabled(false);
    clickAt(checkPoint);
    QCOMPARE(document.text(), QStringLiteral("- [ ] task\n\nsecond\n"));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    const QString mdPath = dir.filePath(QStringLiteral("note.md"));
    QVERIFY(writeTextFile(mdPath, QByteArray("# Title\n\nBody\n")));
    controller.selectFile(mdPath);
    QVERIFY(controller.markdownPreviewAvailable());
    QVERIFY(controller.markdownPreview());
    controller.toggleMarkdownPreview();
    QVERIFY(!controller.markdownPreview());
    controller.selectFile(mdPath);
    QVERIFY(controller.markdownPreview());

    const QString txtPath = dir.filePath(QStringLiteral("note.txt"));
    QVERIFY(writeTextFile(txtPath, QByteArray("plain\n")));
    controller.selectFile(txtPath);
    QVERIFY(!controller.markdownPreviewAvailable());
    QVERIFY(!controller.markdownPreview());
    controller.toggleMarkdownPreview();
    QVERIFY(!controller.markdownPreview());

    const QString largePath = dir.filePath(QStringLiteral("large.md"));
    QByteArray largeData(static_cast<qsizetype>(TextDocument::LargeFileThresholdBytes) + 1, 'a');
    QVERIFY(writeBytes(largePath, largeData));
    controller.selectFile(largePath);
    QVERIFY(controller.document()->isLargeFileMode());
    QVERIFY(!controller.markdownPreviewAvailable());
    QVERIFY(!controller.markdownPreview());

    settings.setMarkdownPreviewDefault(false);
    controller.selectFile(mdPath);
    QVERIFY(controller.markdownPreviewAvailable());
    QVERIFY(!controller.markdownPreview());
    controller.toggleMarkdownPreview();
    QVERIFY(controller.markdownPreview());
    QVERIFY(editor.lineNumbersVisible());
    editor.setLineNumbersVisible(false);
    QVERIFY(!editor.lineNumbersVisible());
}

void TestMnemora::markdownPreviewPaintAndAsync()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral(
        "# Heading\n\n"
        "Some **bold** and [link](https://example.com) text.\n\n"
        "- [ ] task one\n"
        "- [x] task two\n\n"
        "| A | B |\n"
        "| :- | -: |\n"
        "| 1 | 2 |\n\n"
        "> [!note] Note title\n"
        "> quoted text\n\n"
        "```cpp\n"
        "int x = 1;\n"
        "```\n\n"
        "<div style=\"text-align: center\">html <b>bold</b></div>\n")));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(560, 600));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(true);
    QImage image(560, 600, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        editor.paint(&painter);
    }
    QVERIFY(!image.isNull());
    QKeyEvent toEnd(QEvent::KeyPress, Qt::Key_End, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &toEnd);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        editor.paint(&painter);
    }
    QVERIFY(!image.isNull());

    QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixedFont.setStyleHint(QFont::Monospace);
    fixedFont.setPixelSize(12);
    const QFontMetricsF fixedMetrics(fixedFont);
    const qreal lineHeight = std::ceil(fixedMetrics.height() * 1.25);
    const qreal textLeft = 4.0 + 3.0 * fixedMetrics.averageCharWidth() + 28.0;
    QVERIFY(document.loadSynthetic(QStringLiteral("intro\n\n| A | B |\n| --- | --- |\n| one | two |\n")));
    editor.setPreviewEnabled(true);
    const qreal tableTop = 16.0 + 2.0 * lineHeight;
    const qreal tableRow = qMax<qreal>(lineHeight + 10.0, 26.0);
    const QPointF cellPoint(textLeft + 11.0, tableTop + tableRow / 2.0);
    QMouseEvent tablePress(QEvent::MouseButtonPress, cellPoint, cellPoint, cellPoint,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &tablePress);
    QMouseEvent tableRelease(QEvent::MouseButtonRelease, cellPoint, cellPoint, cellPoint,
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &tableRelease);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), 3);

    QString taskDoc = QStringLiteral("- [ ] task\n\n");
    for (int i = 0; i < 80; ++i)
        taskDoc += QStringLiteral("line %1\n").arg(i);
    QVERIFY(document.loadSynthetic(taskDoc));
    editor.setPreviewEnabled(true);
    QKeyEvent toEndTask(QEvent::KeyPress, Qt::Key_End, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &toEndTask);
    editor.setScrollY(0.0);
    const QPointF checkPoint(textLeft + 5.0, 16.0 + lineHeight / 2.0);
    QMouseEvent checkPress(QEvent::MouseButtonPress, checkPoint, checkPoint, checkPoint,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &checkPress);
    QMouseEvent checkRelease(QEvent::MouseButtonRelease, checkPoint, checkPoint, checkPoint,
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &checkRelease);
    QVERIFY(document.lineText(0).startsWith(QStringLiteral("- [x] task")));
    QCOMPARE(editor.scrollY(), 0.0);
    QMouseEvent checkDouble(QEvent::MouseButtonDblClick, checkPoint, checkPoint, checkPoint,
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &checkDouble);
    QCoreApplication::sendEvent(&editor, &checkRelease);
    QVERIFY(document.lineText(0).startsWith(QStringLiteral("- [ ] task")));
    QVERIFY(editor.selectedText().isEmpty());
    QCOMPARE(editor.scrollY(), 0.0);

    QString big;
    for (int i = 0; i < 4000; ++i)
        big += QStringLiteral("Line %1 with **bold** and *italic* text.\n").arg(i);
    QVERIFY(document.loadSynthetic(big));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    QTRY_VERIFY_WITH_TIMEOUT(preview.hasData(), 5000);
    QCOMPARE(preview.lineCount(), document.lineCount());
    document.edit(0, 1, QStringLiteral("X"));
    QTRY_VERIFY_WITH_TIMEOUT(preview.line(0).runs.value(0).text.startsWith(QStringLiteral("X")), 5000);
}

void TestMnemora::markdownTableModelAndFormatting()
{
    QCOMPARE(MarkdownTable::formattedEmpty(2, 1),
             QStringList({QStringLiteral("|     |     |"),
                          QStringLiteral("|:---:|:---:|"),
                          QStringLiteral("|     |     |")}));

    const QStringList lines{
        QStringLiteral("---"),
        QStringLiteral("title: Test"),
        QStringLiteral("---"),
        QStringLiteral(""),
        QStringLiteral("| A | B |"),
        QStringLiteral("| :--- | ---: |"),
        QStringLiteral("| x | y |"),
        QStringLiteral(""),
        QStringLiteral("```md"),
        QStringLiteral("| C | D |"),
        QStringLiteral("| --- | --- |"),
        QStringLiteral("```"),
        QStringLiteral("| a \\| b | c |"),
        QStringLiteral("| --- | --- |")
    };
    const QVector<MarkdownTable> tables = findMarkdownTables(lines);
    QCOMPARE(tables.size(), 2);
    QCOMPARE(tables.at(0).startLine, 4);
    QCOMPARE(tables.at(0).endLine, 6);
    QCOMPARE(tables.at(0).columns(), 2);
    QCOMPARE(tables.at(0).serializeLines(),
             QStringList({QStringLiteral("| A | B |"),
                          QStringLiteral("| :--- | ---: |"),
                          QStringLiteral("| x | y |")}));
    QCOMPARE(tables.at(0).formattedLines(),
             QStringList({QStringLiteral("|  A  |  B  |"),
                          QStringLiteral("|:---:|:---:|"),
                          QStringLiteral("|  x  |  y  |")}));
    QCOMPARE(tables.at(1).startLine, 12);
    QCOMPARE(tables.at(1).header.cells.size(), 2);
    QCOMPARE(tables.at(1).header.cells.at(0).text(), QStringLiteral("a \\| b"));
    QCOMPARE(tables.at(1).header.cells.at(1).text(), QStringLiteral("c"));
    QCOMPARE(tables.at(1).header.serialize(), QStringLiteral("| a \\| b | c |"));
    QVERIFY(looksLikeTableSeparator(QStringLiteral("| :---: | ---: |")));
    QVERIFY(!looksLikeTableSeparator(QStringLiteral("| text | --- |")));

    QCOMPARE(tableCellContentRanges(QStringLiteral("| A | B |")).size(), 2);
    QCOMPARE(markdownTableCellColumnAt(QStringLiteral("| A | B |"), 2), 0);
    QCOMPARE(markdownTableCellColumnAt(QStringLiteral("| A | B |"), 6), 1);
    QCOMPARE(markdownTableCellCaretOffset(QStringLiteral("| A | B |"), 0), 3);
    QCOMPARE(markdownTableCellCaretOffset(QStringLiteral("|  | B |"), 0), 2);
}

void TestMnemora::editorTableOperationsAndUndo()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QString()));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(560, 300));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(false);

    QVERIFY(editor.createTable(2, 1));
    const QString created = QStringLiteral("|     |     |\n|:---:|:---:|\n|     |     |");
    QCOMPARE(document.text(), created);
    QCOMPARE(editor.cursorLine(), 1);
    QVERIFY(editor.cursorColumn() > 1);
    QVERIFY(!editor.createTable(0, 1));
    QVERIFY(!editor.createTable(11, 1));
    QVERIFY(!editor.createTable(2, 21));
    QCOMPARE(document.text(), created);
    QVERIFY(document.undo());
    QCOMPARE(document.text(), QString());
    QVERIFY(document.redo());
    QCOMPARE(document.text(), created);

    const QString original = QStringLiteral("| A | B |\n| :--- | ---: |\n| x | y |\n");
    const auto resetOriginal = [&]() {
        QVERIFY(document.loadSynthetic(original));
        QVERIFY(!document.canUndo());
    };

    resetOriginal();
    QVERIFY(editor.insertTableRowAbove(2, 0));
    const QString insertedAbove = QStringLiteral(
        "| A | B |\n| :--- | ---: |\n|  |  |\n| x | y |\n");
    QCOMPARE(document.text(), insertedAbove);
    QCOMPARE(editor.cursorLine(), 3);
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);
    QVERIFY(document.redo());
    QCOMPARE(document.text(), insertedAbove);

    resetOriginal();
    QVERIFY(editor.insertTableRowBelow(2, 1));
    const QString insertedBelow = QStringLiteral(
        "| A | B |\n| :--- | ---: |\n| x | y |\n|  |  |\n");
    QCOMPARE(document.text(), insertedBelow);
    QCOMPARE(editor.cursorLine(), 4);
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    resetOriginal();
    QVERIFY(!editor.insertTableRowAbove(0, 0));
    QVERIFY(!editor.insertTableRowAbove(1, 0));
    QVERIFY(!editor.deleteTableRow(0, 0));
    QVERIFY(!editor.deleteTableRow(1, 0));
    QCOMPARE(document.text(), original);

    QVERIFY(editor.deleteTableRow(2, 1));
    QCOMPARE(document.text(), QStringLiteral("| A | B |\n| :--- | ---: |\n"));
    QCOMPARE(editor.cursorLine(), 1);
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    QVERIFY(document.loadSynthetic(QStringLiteral(
        "| A | B |\n|:---:|:---:|\n| x | y |\n| z | w |\n")));
    QVERIFY(editor.deleteTableRow(2, 0));
    QVERIFY(editor.deleteTableRow(2, 0));
    QCOMPARE(document.text(), QStringLiteral("| A | B |\n|:---:|:---:|\n"));

    resetOriginal();
    QVERIFY(editor.insertTableColumnLeft(0, 0));
    QCOMPARE(document.text(), QStringLiteral(
        "|  | A | B |\n|:---:| :--- | ---: |\n|  | x | y |\n"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    resetOriginal();
    QVERIFY(editor.insertTableColumnRight(2, 1));
    QCOMPARE(document.text(), QStringLiteral(
        "| A | B |  |\n| :--- | ---: |:---:|\n| x | y |  |\n"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    resetOriginal();
    QVERIFY(editor.deleteTableColumn(0, 0));
    QCOMPARE(document.text(), QStringLiteral("| B |\n| ---: |\n| y |\n"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    QVERIFY(document.loadSynthetic(QStringLiteral("| A |\n| --- |\n| x |\n")));
    QVERIFY(!editor.deleteTableColumn(0, 0));
    QCOMPARE(document.text(), QStringLiteral("| A |\n| --- |\n| x |\n"));

    resetOriginal();
    QVERIFY(editor.formatTable(2, 0));
    QCOMPARE(document.text(), QStringLiteral(
        "|  A  |  B  |\n|:---:|:---:|\n|  x  |  y  |\n"));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    resetOriginal();
    QVERIFY(editor.deleteTable(2, 0));
    QCOMPARE(document.text(), QString());
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);

    QVERIFY(document.loadSynthetic(QStringLiteral(
        "before\n| A |\n| --- |\n| x |\nafter\n")));
    QVERIFY(editor.deleteTable(1, 0));
    QCOMPARE(document.text(), QStringLiteral("before\nafter\n"));

    QVERIFY(document.loadSynthetic(QStringLiteral("text\n")));
    editor.revealRange(0, 0, false);
    QVERIFY(editor.createTable(1, 0));
    QCOMPARE(document.text(), QStringLiteral("|     |\n|:---:|\n\ntext\n"));
    QCOMPARE(editor.cursorLine(), 1);

    QVERIFY(document.loadSynthetic(original));
    editor.setLanguageId(QStringLiteral("plain"));
    QVERIFY(!editor.createTable(1, 0));
    QVERIFY(!editor.formatTable(0, 0));
    QVERIFY(!editor.createTable(1, 0));
    editor.setLanguageId(QStringLiteral("markdown"));

    TextDocument largeDocument;
    QVERIFY(largeDocument.loadSynthetic(
        QString(static_cast<qsizetype>(TextDocument::LargeFileThresholdBytes) + 1,
                QLatin1Char('a'))));
    QVERIFY(largeDocument.isLargeFileMode());
    EditorItem largeEditor;
    largeEditor.setDocument(&largeDocument);
    largeEditor.setLanguageId(QStringLiteral("markdown"));
    QVERIFY(!largeEditor.createTable(1, 0));
    const QVariantMap largeContext = largeEditor.tableContextAt(10, 10);
    QCOMPARE(largeContext.value(QStringLiteral("available")).toBool(), false);
}

void TestMnemora::editorTableNavigationAndContext()
{
    TextDocument document;
    const QString original = QStringLiteral(
        "| A | B |\n"
        "|:---:|:---:|\n"
        "| x | y |\n"
        "| z | w |\n");
    QVERIFY(document.loadSynthetic(original));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(600, 300));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(false);
    editor.setLineNumbersVisible(false);

    const auto expectedColumn = [&](int line, int column) {
        return markdownTableCellCaretOffset(document.lineText(line), column) + 1;
    };
    const auto moveTo = [&](int line, int column) {
        const qint64 offset = document.lineStart(line)
                              + markdownTableCellCaretOffset(document.lineText(line), column);
        editor.revealRange(offset, 0, false);
    };
    const auto sendKey = [&](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QCoreApplication::sendEvent(&editor, &event);
    };

    moveTo(0, 0);
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 1);
    QCOMPARE(editor.cursorColumn(), expectedColumn(0, 1));
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), expectedColumn(2, 0));
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), expectedColumn(2, 1));
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 4);
    QCOMPARE(editor.cursorColumn(), expectedColumn(3, 0));
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 4);
    QCOMPARE(editor.cursorColumn(), expectedColumn(3, 1));
    sendKey(Qt::Key_Tab);
    QCOMPARE(editor.cursorLine(), 4);
    QCOMPARE(editor.cursorColumn(), expectedColumn(3, 1));
    QCOMPARE(document.text(), original);
    QCOMPARE(document.lineCount(), 5);

    sendKey(Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE(editor.cursorLine(), 4);
    QCOMPARE(editor.cursorColumn(), expectedColumn(3, 0));
    sendKey(Qt::Key_Tab, Qt::ShiftModifier);
    sendKey(Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), expectedColumn(2, 0));

    moveTo(2, 1);
    sendKey(Qt::Key_Backtab, Qt::ShiftModifier);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), expectedColumn(2, 0));

    moveTo(0, 1);
    sendKey(Qt::Key_Return);
    QCOMPARE(editor.cursorLine(), 3);
    QCOMPARE(editor.cursorColumn(), expectedColumn(2, 1));

    moveTo(3, 1);
    sendKey(Qt::Key_Return);
    const QString withNewRow = original + QStringLiteral("|  |  |\n");
    QCOMPARE(document.text(), withNewRow);
    QCOMPARE(editor.cursorLine(), 5);
    QVERIFY(editor.cursorColumn() > 1);
    QVERIFY(document.undo());
    QCOMPARE(document.text(), original);
    QVERIFY(document.redo());
    QCOMPARE(document.text(), withNewRow);

    sendKey(Qt::Key_Tab);
    QCOMPARE(document.text(), withNewRow);
    QCOMPARE(document.lineCount(), 6);

    QVERIFY(document.loadSynthetic(QStringLiteral("|     |     |\n|:---:|:---:|")));
    moveTo(0, 1);
    sendKey(Qt::Key_Return);
    QCOMPARE(document.text(), QStringLiteral(
        "|     |     |\n|:---:|:---:|\n|  |  |"));
    QCOMPARE(editor.cursorLine(), 3);

    QVERIFY(document.loadSynthetic(original));
    editor.setPreviewEnabled(false);
    editor.setScrollY(0.0);
    QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixedFont.setStyleHint(QFont::Monospace);
    fixedFont.setPixelSize(12);
    const QFontMetricsF fixedMetrics(fixedFont);
    const qreal lineHeight = std::ceil(fixedMetrics.height() * 1.25);
    const qreal charWidth = fixedMetrics.averageCharWidth();
    const qreal textLeft = qMax<qreal>(20.0, 12.0 * 1.75);
    const QPointF point(textLeft + 7.0 * charWidth, 16.0 + 2.0 * lineHeight + lineHeight / 2.0);
    const QVariantMap context = editor.tableContextAt(point.x(), point.y());
    QVERIFY(context.value(QStringLiteral("available")).toBool());
    QVERIFY(context.value(QStringLiteral("inTable")).toBool());
    QCOMPARE(context.value(QStringLiteral("line")).toInt(), 2);
    QCOMPARE(context.value(QStringLiteral("column")).toInt(), 1);
    QVERIFY(context.value(QStringLiteral("canDeleteRow")).toBool());
    QVERIFY(context.value(QStringLiteral("canDeleteColumn")).toBool());

    const QVariantMap headerContext = editor.tableContextAt(
        textLeft + charWidth, 16.0 + lineHeight / 2.0);
    QVERIFY(headerContext.value(QStringLiteral("inTable")).toBool());
    QCOMPARE(headerContext.value(QStringLiteral("line")).toInt(), 0);
    QVERIFY(headerContext.value(QStringLiteral("isHeader")).toBool());
    QVERIFY(!headerContext.value(QStringLiteral("canDeleteRow")).toBool());
    QVERIFY(!headerContext.value(QStringLiteral("canInsertRowAbove")).toBool());

    QVERIFY(document.loadSynthetic(QStringLiteral(
        "| A | B |\n|:---:|:---:|\n|  |  |\n")));
    editor.setPreviewEnabled(true);
    moveTo(2, 0);
    QKeyEvent typeText(QEvent::KeyPress, Qt::Key_Q, Qt::NoModifier, QStringLiteral("Q"));
    QCoreApplication::sendEvent(&editor, &typeText);
    QCOMPARE(document.lineText(2), QStringLiteral("| Q |  |"));
    QVERIFY(!editor.caretRect().isEmpty());

    QVERIFY(document.loadSynthetic(QStringLiteral("| A |\n| --- |\n| x |\n")));
    editor.setPreviewEnabled(true);
    moveTo(2, 0);
    for (int i = 0; i < 20; ++i)
        sendKey(Qt::Key_Backspace);
    QCOMPARE(document.text(), QStringLiteral("| A |\n| --- |\n|  |\n"));

    QVERIFY(document.loadSynthetic(QStringLiteral("| A |\n| --- |\n| x |\n")));
    editor.revealRange(document.lineStart(2) + 2, 0, false);
    for (int i = 0; i < 20; ++i)
        sendKey(Qt::Key_Delete);
    QCOMPARE(document.text(), QStringLiteral("| A |\n| --- |\n|  |\n"));

    const QString selectable = QStringLiteral(
        "Intro\n\n| A | B |\n|:---:|:---:|\n| x | y |\n\nOutro\n");
    QVERIFY(document.loadSynthetic(selectable));
    editor.setPreviewEnabled(true);
    editor.setLineNumbersVisible(false);
    editor.setScrollY(0.0);
    const qreal tableTop = 16.0 + 2.0 * lineHeight;
    const qreal tableRow = qMax<qreal>(lineHeight + 10.0, 26.0);
    const qreal selectTextLeft = qMax<qreal>(20.0, 12.0 * 1.75);
    const QPointF headerCell0(selectTextLeft + 11.0, tableTop + tableRow / 2.0);
    const QPointF headerCell1(selectTextLeft + 70.0, tableTop + tableRow / 2.0);
    const QPointF dataCell0(selectTextLeft + 11.0, tableTop + tableRow + tableRow / 2.0);
    const QPointF dataCell1(selectTextLeft + 70.0, tableTop + tableRow + tableRow / 2.0);
    const QString tableSource = QStringLiteral(
        "| A | B |\n|:---:|:---:|\n| x | y |");
    const auto drag = [&](const QPointF &from, const QPointF &to) {
        QMouseEvent press(QEvent::MouseButtonPress, from, from, from, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &press);
        QMouseEvent move(QEvent::MouseMove, to, to, to, Qt::NoButton, Qt::LeftButton,
                         Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, to, to, to, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &release);
    };
    const auto pressControl = [&](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
        QCoreApplication::sendEvent(&editor, &event);
    };
    const auto pressKey = [&](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &event);
    };
    QClipboard *clipboard = QGuiApplication::clipboard();

    drag(headerCell0, headerCell0 + QPointF(8.0, 0.0));
    QKeyEvent ctrlPress(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &ctrlPress);
    QKeyEvent ctrlRelease(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &ctrlRelease);
    if (clipboard) {
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A"));
        clipboard->setText(QStringLiteral("Q"));
        pressControl(Qt::Key_V);
        QVERIFY(document.text().contains(QStringLiteral("| Q | B |")));
        QVERIFY(document.undo());
        QCOMPARE(document.text(), selectable);
    }

    QVERIFY(document.loadSynthetic(selectable));
    drag(headerCell0, headerCell1);
    if (clipboard) {
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A\tB"));
    }
    pressKey(Qt::Key_Delete);
    QVERIFY(document.text().contains(QStringLiteral("|   |   |")));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), selectable);

    QVERIFY(document.loadSynthetic(selectable));
    drag(headerCell0, dataCell0);
    if (clipboard) {
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A\nx"));
    }
    pressKey(Qt::Key_Delete);
    QVERIFY(document.text().contains(QStringLiteral("|   | B |")));
    QVERIFY(document.text().contains(QStringLiteral("|   | y |")));
    QVERIFY(document.undo());
    QCOMPARE(document.text(), selectable);

    QVERIFY(document.loadSynthetic(selectable));
    drag(headerCell0, dataCell1);
    if (clipboard) {
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), tableSource);
        pressControl(Qt::Key_X);
        QVERIFY(!document.text().contains(tableSource));
        pressControl(Qt::Key_V);
        QCOMPARE(document.text(), selectable);
    } else {
        pressKey(Qt::Key_Delete);
        QVERIFY(!document.text().contains(tableSource));
    }

    if (clipboard) {
        QVERIFY(document.loadSynthetic(selectable));
        drag(headerCell0, headerCell0 + QPointF(8.0, 0.0));
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A"));
        QVERIFY(document.loadSynthetic(QString()));
        pressControl(Qt::Key_V);
        QCOMPARE(document.text(), QStringLiteral("|  A  |\n|:---:|"));

        QVERIFY(document.loadSynthetic(selectable));
        drag(headerCell0, headerCell1);
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A\tB"));
        QVERIFY(document.loadSynthetic(QString()));
        pressControl(Qt::Key_V);
        QCOMPARE(document.text(), QStringLiteral("|  A  |  B  |\n|:---:|:---:|"));

        QVERIFY(document.loadSynthetic(selectable));
        drag(headerCell0, dataCell0);
        pressControl(Qt::Key_C);
        QCOMPARE(clipboard->text(), QStringLiteral("A\nx"));
        QVERIFY(document.loadSynthetic(QString()));
        pressControl(Qt::Key_V);
        QCOMPARE(document.text(), QStringLiteral("|  A  |\n|:---:|\n|  x  |"));

        QVERIFY(document.loadSynthetic(selectable));
        drag(headerCell0, headerCell1);
        pressControl(Qt::Key_C);
        QVERIFY(document.loadSynthetic(selectable));
        editor.revealRange(document.lineStart(4)
                           + markdownTableCellCaretOffset(document.lineText(4), 0),
                           0, false);
        pressControl(Qt::Key_V);
        QCOMPARE(document.lineText(4), QStringLiteral("| A | B |"));
    }
}

void TestMnemora::noteIndexWikiLinksBacklinksTags()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/folder")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/other")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Note.md"), QByteArray("# Note\nHello world\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/folder/Dup.md"), QByteArray("# Folder dup\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/other/Dup.md"), QByteArray("# Other dup\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Linker.md"), QByteArray(
        "# Linker\n"
        "Links: [[Note]] [[Note#Note|Alias]] [[folder/Dup]] [[#Linker]] ![[Note]]\n"
        "#tag1 #nested/tag `#code` https://example.com/#url\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/other/Same.md"), QByteArray("[[Dup]]\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/folder/Same.md"), QByteArray("[[Dup]]\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Meta.md"), QByteArray(
        "---\n"
        "tags: [alpha, #beta]\n"
        "---\n"
        "Body #gamma\n")));

    NoteIndex index;
    index.setVaultRoot(root);
    QCOMPARE(index.resolveWikiTarget(QStringLiteral("Note"), QStringLiteral("Linker.md")),
             QStringLiteral("Note.md"));
    QCOMPARE(index.resolveWikiTarget(QStringLiteral("folder/Dup"), QStringLiteral("Linker.md")),
             QStringLiteral("folder/Dup.md"));
    QCOMPARE(index.resolveWikiTarget(QStringLiteral("Dup"), QStringLiteral("other/Same.md")),
             QStringLiteral("other/Dup.md"));
    QCOMPARE(index.resolveWikiTarget(QStringLiteral("Dup"), QStringLiteral("folder/Same.md")),
             QStringLiteral("folder/Dup.md"));
    QCOMPARE(index.resolveWikiTarget(QStringLiteral("Dup"), QStringLiteral("Linker.md")),
             QStringLiteral("other/Dup.md"));
    QVERIFY(index.resolveWikiTarget(QStringLiteral("Missing"), QStringLiteral("Linker.md")).isEmpty());
    QCOMPARE(index.headingLine(QStringLiteral("Note.md"), QStringLiteral("note")), 0);
    QCOMPARE(index.headingLine(QStringLiteral("Note.md"), QStringLiteral("Hello")), -1);

    const QVariantList backlinks = index.backlinksForPath(root + QStringLiteral("/Note.md"));
    QVERIFY(!backlinks.isEmpty());
    bool foundNoteLink = false;
    bool foundEmbed = false;
    for (const QVariant &value : backlinks) {
        const QVariantMap map = value.toMap();
        QCOMPARE(map.value(QStringLiteral("relPath")).toString(), QStringLiteral("Linker.md"));
        QCOMPARE(map.value(QStringLiteral("line")).toInt(), 2);
        if (map.value(QStringLiteral("snippet")).toString().contains(QStringLiteral("[[Note]]")))
            foundNoteLink = true;
        if (map.value(QStringLiteral("snippet")).toString().contains(QStringLiteral("![[Note]]")))
            foundEmbed = true;
    }
    QVERIFY(foundNoteLink);
    QVERIFY(foundEmbed);

    const QVariantList tags = index.tags();
    QStringList tagNames;
    for (const QVariant &value : tags)
        tagNames << value.toMap().value(QStringLiteral("tag")).toString().toLower();
    QVERIFY(tagNames.contains(QStringLiteral("tag1")));
    QVERIFY(tagNames.contains(QStringLiteral("nested/tag")));
    QVERIFY(tagNames.contains(QStringLiteral("alpha")));
    QVERIFY(tagNames.contains(QStringLiteral("beta")));
    QVERIFY(tagNames.contains(QStringLiteral("gamma")));
    QVERIFY(!tagNames.contains(QStringLiteral("code")));
    QVERIFY(!tagNames.contains(QStringLiteral("url")));
    const QVariantList matches = index.tagMatches(QStringLiteral("tag1"));
    QVERIFY(!matches.isEmpty());
    QCOMPARE(matches.first().toMap().value(QStringLiteral("relPath")).toString(), QStringLiteral("Linker.md"));
    QCOMPARE(matches.first().toMap().value(QStringLiteral("line")).toInt(), 3);

    QCOMPARE(index.embedExcerptForTarget(QStringLiteral("Note"), root + QStringLiteral("/Linker.md")),
             QStringLiteral("Note"));

    const QVariantList dupSuggestions = index.wikiSuggestions(
        QStringLiteral("Dup"), QString(), false, root + QStringLiteral("/Linker.md"));
    QCOMPARE(dupSuggestions.size(), 2);
    const QString dupLabel = dupSuggestions.first().toMap().value(QStringLiteral("label")).toString();
    QVERIFY(dupLabel.contains(QStringLiteral("other")) || dupLabel.contains(QStringLiteral("folder")));
    const QVariantList headingSuggestions = index.wikiSuggestions(
        QStringLiteral("Note"), QString(), true, root + QStringLiteral("/Linker.md"));
    QVERIFY(!headingSuggestions.isEmpty());
    QCOMPARE(headingSuggestions.first().toMap().value(QStringLiteral("insertText")).toString(),
             QStringLiteral("[[Note#Note]]"));
}

void TestMnemora::noteIndexSearchQuickSwitchIconsTemplates()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/folder")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/Templates")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Note.md"), QByteArray("one needle line\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/folder/Cpp.cpp"), QByteArray("int needle = 1;\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/folder/Child.md"), QByteArray("# Child\nchild excerpt\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/image.png"), QByteArray("png")));
    QVERIFY(writeTextFile(root + QStringLiteral("/.secret.md"), QByteArray("needle\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Templates/basic.md"), QByteArray(
        "# {{title}}\n{{date}} {{time}} {{date:YYYY/MM/DD}} {{time:HH-mm:ss}} {{unknown}}\n")));

    NoteIndex index;
    index.setVaultRoot(root);
    QVariantList files = index.quickSwitchFiles(QStringLiteral("note"));
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().toMap().value(QStringLiteral("relPath")).toString(), QStringLiteral("Note.md"));
    QCOMPARE(files.first().toMap().value(QStringLiteral("iconName")).toString(), QStringLiteral("file"));
    QVERIFY(index.quickSwitchFiles(QStringLiteral("secret")).isEmpty());
    index.setShowHidden(true);
    QVERIFY(!index.quickSwitchFiles(QStringLiteral("secret")).isEmpty());
    index.setShowHidden(false);
    QVERIFY(index.quickSwitchFiles(QStringLiteral("image")).isEmpty());

    QSignalSpy resultsSpy(&index, &NoteIndex::searchResultsChanged);
    index.startSearch(QStringLiteral("needle"), false);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning() && !index.searchResults().isEmpty(), 4000);
    QCOMPARE(index.searchResults().size(), 2);
    QVariantMap first = index.searchResults().first().toMap();
    QVERIFY(first.value(QStringLiteral("match")).toString() == QStringLiteral("needle"));
    QVERIFY(!first.value(QStringLiteral("before")).toString().isEmpty());
    QVERIFY(resultsSpy.count() > 0);
    index.startSearch(QStringLiteral("NEEDLE"), true);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning(), 4000);
    QVERIFY(index.searchResults().isEmpty());
    index.startSearch(QStringLiteral("NEEDLE"), false);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning() && index.searchResults().size() == 2, 4000);
    index.cancelSearch();

    QString error;
    QVERIFY(index.setIcon(QStringLiteral("Note.md"), QStringLiteral("star"), false, &error));
    QCOMPARE(index.iconNameForPath(QStringLiteral("Note.md"), false), QStringLiteral("star"));
    QVERIFY(readBytes(root + QStringLiteral("/Note.md")).startsWith("---\nicon: star\n---\n"));
    QVERIFY(index.setIcon(QStringLiteral("Note.md"), QString(), false, &error));
    QCOMPARE(index.iconNameForPath(QStringLiteral("Note.md"), false), QStringLiteral("file"));
    QVERIFY(index.setIcon(QStringLiteral("folder"), QStringLiteral("book"), true, &error));
    QCOMPARE(index.iconNameForPath(QStringLiteral("folder"), true), QStringLiteral("book"));
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/.mnemora/icons.json")));
    QVERIFY(index.setIcon(QStringLiteral("folder"), QString(), true, &error));
    QCOMPARE(index.iconNameForPath(QStringLiteral("folder"), true), QStringLiteral("folder"));
    QVERIFY(!index.setIcon(QStringLiteral("Note.md"), QStringLiteral("no-such-icon"), false, &error));

    const QVariantList templates = index.templates();
    QCOMPARE(templates.size(), 1);
    QCOMPARE(templates.first().toMap().value(QStringLiteral("relPath")).toString(),
             QStringLiteral("Templates/basic.md"));
    const QString rendered = index.renderTemplate(QStringLiteral("Templates/basic.md"),
                                                 QStringLiteral("My Title"), &error);
    QVERIFY(error.isEmpty());
    QVERIFY(rendered.startsWith(QStringLiteral("# My Title\n")));
    QVERIFY(rendered.contains(QStringLiteral("{{unknown}}")));
    QVERIFY(!rendered.contains(QStringLiteral("{{title}}")));
    QVERIFY(!index.renderTemplate(QStringLiteral("../Note.md"), QStringLiteral("x"), &error).size());
    QVERIFY(!error.isEmpty());
    QVERIFY(index.embedExcerptForTarget(QStringLiteral("folder/Child"), root + QStringLiteral("/Note.md")).contains(QStringLiteral("Child")));
}

void TestMnemora::noteIndexLinkRewrites()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/folder")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Note.md"), QByteArray("# Note\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/folder/PathNote.md"), QByteArray("# Path\n")));
    const QByteArray oldContent(
        "[[Note]] [[Note|Alias]] [[Note#Heading]] ![[Note]] [[folder/PathNote]] `[[Note]]`\n"
        "```\n[[Note]]\n```\n");
    QVERIFY(writeTextFile(root + QStringLiteral("/Other.md"), oldContent));
    QVERIFY(writeTextFile(root + QStringLiteral("/Crlf.md"),
                          QByteArray("[[Note]]\r\nsecond\r\n")));

    NoteIndex index;
    index.setVaultRoot(root);
    QString updated;
    QStringList errors;
    QVERIFY(QFile::rename(root + QStringLiteral("/Note.md"), root + QStringLiteral("/Renamed.md")));
    QVERIFY(index.rewriteLinksAfterMove(root + QStringLiteral("/Note.md"),
                                        root + QStringLiteral("/Renamed.md"),
                                        QString(), false, QString(), &updated, &errors));
    QVERIFY(errors.isEmpty());
    QByteArray rewritten = readBytes(root + QStringLiteral("/Other.md"));
    QVERIFY(rewritten.contains("[[Renamed]] [[Renamed|Alias]] [[Renamed#Heading]] ![[Renamed]]"));
    QVERIFY(rewritten.contains("`[[Note]]`"));
    QVERIFY(rewritten.contains("```\n[[Note]]\n```"));
    QVERIFY(readBytes(root + QStringLiteral("/Crlf.md")).startsWith("[[Renamed]]\r\nsecond\r\n"));

    QVERIFY(QFile::rename(root + QStringLiteral("/folder/PathNote.md"),
                          root + QStringLiteral("/PromptNote.md")));
    QVERIFY(index.rewriteLinksAfterMove(root + QStringLiteral("/folder/PathNote.md"),
                                        root + QStringLiteral("/PromptNote.md"),
                                        QString(), false, QString(), &updated, &errors));
    QVERIFY(errors.isEmpty());
    QVERIFY(readBytes(root + QStringLiteral("/Other.md")).contains("[[PromptNote]]"));

    QVERIFY(QDir().mkpath(root + QStringLiteral("/folder2")));
    QVERIFY(QFile::rename(root + QStringLiteral("/PromptNote.md"),
                          root + QStringLiteral("/folder2/PromptNote.md")));
    QVERIFY(index.rewriteLinksAfterMove(root + QStringLiteral("/PromptNote.md"),
                                        root + QStringLiteral("/folder2/PromptNote.md"),
                                        QString(), false, QString(), &updated, &errors));
    QVERIFY(errors.isEmpty());
    // A simple basename link still resolves and is left untouched by the move.
    QVERIFY(readBytes(root + QStringLiteral("/Other.md")).contains("[[PromptNote]]"));

    // Modified open buffer is updated in memory and the disk file is left alone.
    QVERIFY(writeTextFile(root + QStringLiteral("/Open.md"), QByteArray("[[Note2]] and unsaved\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Note2.md"), QByteArray("# N2\n")));
    QVERIFY(QFile::rename(root + QStringLiteral("/Note2.md"), root + QStringLiteral("/Moved.md")));
    QVERIFY(index.rewriteLinksAfterMove(root + QStringLiteral("/Note2.md"),
                                        root + QStringLiteral("/Moved.md"),
                                        root + QStringLiteral("/Open.md"), true,
                                        QStringLiteral("[[Note2]] and unsaved\n"), &updated, &errors));
    QCOMPARE(updated, QStringLiteral("[[Moved]] and unsaved\n"));
    QCOMPARE(readBytes(root + QStringLiteral("/Open.md")), QByteArray("[[Note2]] and unsaved\n"));
}

void TestMnemora::appControllerNoteLinksTemplatesAndIcons()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/Templates")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Linker.md"), QByteArray("[[Missing]]\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Target.md"), QByteArray("# Intro\nBody\n# Tail\n")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Templates/t.md"), QByteArray("# {{title}}\n{{date}}\n")));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFolder(root);
    QCOMPARE(controller.openVaultFile(QStringLiteral("Linker.md")), 0);
    QSignalSpy revealSpy(&controller, &AppController::revealLineRequested);

    // Existing note with a heading.
    QCOMPARE(controller.openNoteLink(QStringLiteral("Target#Tail")), 0);
    QCOMPARE(controller.selectedKind(), QStringLiteral("folder"));
    QCOMPARE(QFileInfo(controller.document()->filePath()).fileName(), QStringLiteral("Target.md"));
    QTRY_VERIFY_WITH_TIMEOUT(revealSpy.count() > 0, 1000);
    QCOMPARE(revealSpy.last().at(0).toInt(), 2);

    // Missing note is created next to the current note and opened.
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/Target.md")));
    QCOMPARE(controller.openVaultFile(QStringLiteral("Linker.md")), 0);
    QCOMPARE(controller.openNoteLink(QStringLiteral("Missing")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/Missing.md")));
    QCOMPARE(QFileInfo(controller.document()->filePath()).fileName(), QStringLiteral("Missing.md"));

    // Missing heading reports an error.
    QCOMPARE(controller.openNoteLink(QStringLiteral("Target#NoSuch")), 0);
    QCOMPARE(controller.errorKey(), QStringLiteral("error.heading_not_found"));

    // Template creation.
    QCOMPARE(controller.createFileFromTemplate(QString(), QStringLiteral("FromTemplate.md"),
                                               QStringLiteral("Templates/t.md")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/FromTemplate.md")));
    QByteArray created = readBytes(root + QStringLiteral("/FromTemplate.md"));
    QVERIFY(created.startsWith("# FromTemplate\n"));
    QVERIFY(!created.contains("{{"));

    // Icons.
    QCOMPARE(controller.setNoteIcon(QStringLiteral("Target.md"), QStringLiteral("star"), false), 0);
    QCOMPARE(controller.vault()->absolutePath(QStringLiteral("Target.md")),
             controller.vault()->absolutePath(QStringLiteral("Target.md")));
    QCOMPARE(controller.notes()->iconNameForPath(QStringLiteral("Target.md"), false), QStringLiteral("star"));
    QCOMPARE(controller.setNoteIcon(QStringLiteral("Target.md"), QStringLiteral("bad-icon"), false), 2);
    QCOMPARE(controller.errorKey(), QStringLiteral("error.icon_failed"));

    // Renaming a note updates links in another file on disk.
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/Missing.md")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Referrer.md"), QByteArray("See [[Missing]].\n")));
    controller.vault()->refresh();
    QCOMPARE(controller.vault()->renameItem(QStringLiteral("Missing.md"), QStringLiteral("Renamed.md")), 0);
    QVERIFY(readBytes(root + QStringLiteral("/Referrer.md")).contains("[[Renamed]]"));

    // Modified open referring note is rewritten in memory and saved later.
    QVERIFY(writeTextFile(root + QStringLiteral("/OtherRef.md"), QByteArray("See [[Target]]\n")));
    controller.vault()->refresh();
    QCOMPARE(controller.openVaultFile(QStringLiteral("OtherRef.md")), 0);
    controller.document()->edit(controller.document()->length(), 0, QStringLiteral("unsaved\n"));
    QVERIFY(controller.editorModified());
    QCOMPARE(controller.vault()->renameItem(QStringLiteral("Target.md"),
                                            QStringLiteral("TargetRenamed.md")), 0);
    QVERIFY(controller.document()->text().contains(QStringLiteral("[[TargetRenamed]]")));
    QVERIFY(controller.document()->text().contains(QStringLiteral("unsaved")));
    QVERIFY(!readBytes(root + QStringLiteral("/OtherRef.md")).contains("TargetRenamed"));
    QCOMPARE(controller.saveDocument(), 0);
    QVERIFY(readBytes(root + QStringLiteral("/OtherRef.md")).contains("[[TargetRenamed]]"));
}

void TestMnemora::editorItemWikiCompletionAndLinks()
{
    TextDocument document;
    QVERIFY(document.loadSynthetic(QStringLiteral("[[No")));
    EditorItem editor;
    editor.setDocument(&document);
    editor.setSize(QSizeF(600, 300));
    editor.setFontPixelSize(12);
    editor.setLanguageId(QStringLiteral("markdown"));
    editor.setPreviewEnabled(true);

    QSignalSpy completionSpy(&editor, &EditorItem::completionRequested);
    QKeyEvent toEnd(QEvent::KeyPress, Qt::Key_End, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &toEnd);
    QVERIFY(completionSpy.count() > 0);
    const QList<QVariant> lastArgs = completionSpy.last();
    QCOMPARE(lastArgs.at(0).toString(), QStringLiteral("No"));
    QCOMPARE(lastArgs.at(2).toBool(), false);
    editor.applyWikiCompletion(QStringLiteral("[[Note]]"));
    QCOMPARE(document.text(), QStringLiteral("[[Note]]"));

    QVERIFY(document.loadSynthetic(QStringLiteral("[[Other]]")));
    editor.setPreviewEnabled(false);
    QSignalSpy noteLinkSpy(&editor, &EditorItem::noteLinkActivated);
    const QPointF textPoint(72.0, 26.0);
    QMouseEvent press(QEvent::MouseButtonPress, textPoint, textPoint, textPoint,
                      Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, textPoint, textPoint, textPoint,
                        Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
    QCoreApplication::sendEvent(&editor, &release);
    QVERIFY(noteLinkSpy.count() > 0);
    QCOMPARE(noteLinkSpy.last().at(0).toString(), QStringLiteral("Other"));

    QFont renderFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    renderFont.setPixelSize(12);
    const QFontMetricsF renderMetrics(renderFont);
    const qreal renderLineHeight = std::ceil(renderMetrics.height() * 1.25);
    const qreal renderTextLeft = 4.0 + 3.0 * renderMetrics.averageCharWidth() + 28.0;
    QVERIFY(document.loadSynthetic(QStringLiteral("intro\n\n[[Other]]\n\n![[Other]]\n")));
    editor.setPreviewEnabled(true);
    const QSignalSpy renderedSpy(&editor, &EditorItem::noteLinkActivated);
    const auto clickPlain = [&editor](const QPointF &point) {
        QMouseEvent press(QEvent::MouseButtonPress, point, point, point, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, point, point, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &release);
    };
    clickPlain(QPointF(renderTextLeft + 20.0, 16.0 + 2.0 * renderLineHeight + renderLineHeight / 2.0));
    QVERIFY(renderedSpy.count() > 0);
    QCOMPARE(renderedSpy.last().at(0).toString(), QStringLiteral("Other"));
    clickPlain(QPointF(renderTextLeft + 20.0, 16.0 + 4.0 * renderLineHeight + renderLineHeight / 2.0));
    QVERIFY(renderedSpy.count() > 1);
    QCOMPARE(renderedSpy.last().at(0).toString(), QStringLiteral("Other"));

    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &escape);
}

void TestMnemora::gitServiceStatusDiffStageCommit()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = temp.path() + QStringLiteral("/repo");
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("init")));

    GitService git;
    QSignalSpy errorSpy(&git, &GitService::errorOccurred);
    git.setVaultRoot(repo);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("main"), 5000);
    QCOMPARE(git.changeCount(), 0);
    QCOMPARE(git.ahead(), 0);
    QCOMPARE(git.behind(), 0);

    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\ntwo\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/new.txt"), "fresh\n"));
    git.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 2, 5000);
    QCOMPARE(git.stagedCount(), 0);
    QCOMPARE(git.conflictedCount(), 0);

    bool sawUnstaged = false;
    bool sawUntracked = false;
    for (const QVariant &value : git.changes()) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("path")).toString() == QStringLiteral("a.txt")
            && entry.value(QStringLiteral("state")).toString() == QStringLiteral("unstaged"))
            sawUnstaged = true;
        if (entry.value(QStringLiteral("path")).toString() == QStringLiteral("new.txt")
            && entry.value(QStringLiteral("state")).toString() == QStringLiteral("untracked"))
            sawUntracked = true;
    }
    QVERIFY(sawUnstaged);
    QVERIFY(sawUntracked);

    git.loadDiff(QStringLiteral("a.txt"), QStringLiteral("unstaged"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.diffLoading() && git.diffText().contains(QStringLiteral("+two")),
                             5000);
    QCOMPARE(git.diffError(), QString());

    git.loadDiff(QStringLiteral("new.txt"), QStringLiteral("untracked"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.diffLoading() && git.diffText().contains(QStringLiteral("+fresh")),
                             5000);

    QVERIFY(writeTextFile(repo + QStringLiteral("/bin.dat"), QByteArray("\0\1\2", 3)));
    git.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 3, 5000);
    git.loadDiff(QStringLiteral("bin.dat"), QStringLiteral("untracked"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.diffLoading() && git.diffBinary(), 5000);

    git.stage(QStringLiteral("a.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 1, 5000);
    QCOMPARE(git.changeCount(), 3);
    git.loadDiff(QStringLiteral("a.txt"), QStringLiteral("staged"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.diffLoading() && git.diffText().contains(QStringLiteral("+two")),
                             5000);

    const int errorCount = errorSpy.count();
    git.commit(QStringLiteral("   "));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > errorCount, 5000);
    QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.empty_message"));

    git.commit(QStringLiteral("only staged"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.changeCount() == 2, 5000);
    QByteArray show;
    QVERIFY(runGitCommand(repo, {QStringLiteral("show"), QStringLiteral("--name-only"),
                                 QStringLiteral("--format="), QStringLiteral("HEAD")}, &show));
    QVERIFY(show.contains("a.txt"));
    QVERIFY(!show.contains("new.txt"));

    git.commit(QStringLiteral("stage all"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.changeCount() == 0, 5000);
    QCOMPARE(git.ahead(), 0);
    QCOMPARE(git.behind(), 0);
    QVERIFY(runGitCommand(repo, {QStringLiteral("show"), QStringLiteral("--name-only"),
                                 QStringLiteral("--format="), QStringLiteral("HEAD")}, &show));
    QVERIFY(show.contains("new.txt"));

    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\ntwo\nthree\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/other.txt"), "other\n"));
    git.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(git.changeCount() == 2, 5000);
    git.stageAll();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 2, 5000);
    git.unstageAll();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 0 && git.changeCount() == 2,
                             5000);
}

void TestMnemora::gitServicePushPullAndUpstream()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString bare = temp.path() + QStringLiteral("/remote.git");
    const QString repo = temp.path() + QStringLiteral("/repo");
    QVERIFY(QDir().mkpath(bare));
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("init"), QStringLiteral("--bare"),
                                        QStringLiteral("-b"), QStringLiteral("main"), bare}));
    GitDaemon daemon;
    QVERIFY(daemon.start(temp.path()));
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "initial\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("initial")));
    QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                 QStringLiteral("origin"), daemon.url(QStringLiteral("remote.git"))}));

    GitService git;
    QSignalSpy upstreamSpy(&git, &GitService::pushUpstreamRequested);
    git.setVaultRoot(repo);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("main"), 5000);

    git.push();
    QTRY_COMPARE_WITH_TIMEOUT(upstreamSpy.count(), 1, 5000);
    QCOMPARE(upstreamSpy.at(0).at(0).toString(), QStringLiteral("main"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    git.pushUpstream(QStringLiteral("main"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QByteArray remoteLog;
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("--git-dir"), bare,
                                        QStringLiteral("log"), QStringLiteral("--oneline"),
                                        QStringLiteral("-1"), QStringLiteral("main")}, &remoteLog));
    QVERIFY(remoteLog.contains("initial"));

    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "local\n"));
    git.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(git.changeCount() == 1, 5000);
    git.commit(QStringLiteral("local change"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.changeCount() == 0, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.ahead(), 1, 5000);
    QCOMPARE(git.behind(), 0);
    git.push();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.ahead(), 0, 5000);
    QCOMPARE(git.behind(), 0);
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("--git-dir"), bare,
                                        QStringLiteral("log"), QStringLiteral("--oneline"),
                                        QStringLiteral("-1"), QStringLiteral("main")}, &remoteLog));
    QVERIFY(remoteLog.contains("local change"));

    const QString other = temp.path() + QStringLiteral("/other");
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("clone"), bare, other}));
    QVERIFY(runGitCommand(other, {QStringLiteral("config"), QStringLiteral("user.name"),
                                  QStringLiteral("Other")}));
    QVERIFY(runGitCommand(other, {QStringLiteral("config"), QStringLiteral("user.email"),
                                  QStringLiteral("other@example.com")}));
    QVERIFY(writeTextFile(other + QStringLiteral("/a.txt"), "remote\n"));
    QVERIFY(commitGitAll(other, QStringLiteral("remote change")));
    QVERIFY(runGitCommand(other, {QStringLiteral("push"), QStringLiteral("origin"),
                                  QStringLiteral("main")}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("fetch"), QStringLiteral("--quiet")}));
    git.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(git.behind(), 1, 5000);
    QCOMPARE(git.ahead(), 0);

    QSignalSpy workSpy(&git, &GitService::worktreeChanged);
    git.pull();
    QTRY_VERIFY_WITH_TIMEOUT(workSpy.count() >= 1 && !git.busy(), 10000);
    QVERIFY(readBytes(repo + QStringLiteral("/a.txt")).contains("remote"));
    QTRY_COMPARE_WITH_TIMEOUT(git.behind(), 0, 5000);
    QCOMPARE(git.ahead(), 0);

    QVERIFY(runGitCommand(repo, {QStringLiteral("checkout"), QStringLiteral("-b"),
                                 QStringLiteral("feature")}));
    git.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("feature"), 5000);
    QSignalSpy featureSpy(&git, &GitService::pushUpstreamRequested);
    git.push();
    QTRY_COMPARE_WITH_TIMEOUT(featureSpy.count(), 1, 5000);
    git.pushUpstream(featureSpy.at(0).at(0).toString());
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QByteArray remoteRef;
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("--git-dir"), bare,
                                        QStringLiteral("rev-parse"), QStringLiteral("--verify"),
                                        QStringLiteral("refs/heads/feature")}, &remoteRef));
    QVERIFY(!remoteRef.trimmed().isEmpty());
}

void TestMnemora::gitServicePullConflictAbortAndResolve()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString bare = temp.path() + QStringLiteral("/remote.git");
    const QString repo = temp.path() + QStringLiteral("/repo");
    const QString other = temp.path() + QStringLiteral("/other");
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "base\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("base")));
    QVERIFY(QDir().mkpath(bare));
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("init"), QStringLiteral("--bare"),
                                        QStringLiteral("-b"), QStringLiteral("main"), bare}));
    GitDaemon daemon;
    QVERIFY(daemon.start(temp.path()));
    QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                 QStringLiteral("origin"), daemon.url(QStringLiteral("remote.git"))}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("push"), QStringLiteral("-u"),
                                 QStringLiteral("origin"), QStringLiteral("main")}));
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("clone"), bare, other}));
    QVERIFY(runGitCommand(other, {QStringLiteral("config"), QStringLiteral("user.name"),
                                  QStringLiteral("Other")}));
    QVERIFY(runGitCommand(other, {QStringLiteral("config"), QStringLiteral("user.email"),
                                  QStringLiteral("other@example.com")}));

    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "local\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("local")));
    QVERIFY(writeTextFile(other + QStringLiteral("/a.txt"), "remote\n"));
    QVERIFY(commitGitAll(other, QStringLiteral("remote")));
    QVERIFY(runGitCommand(other, {QStringLiteral("push"), QStringLiteral("origin"),
                                  QStringLiteral("main")}));

    GitService git;
    QSignalSpy conflictSpy(&git, &GitService::mergeConflictDetected);
    QSignalSpy workSpy(&git, &GitService::worktreeChanged);
    git.setVaultRoot(repo);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("main"), 5000);

    git.pull();
    QTRY_COMPARE_WITH_TIMEOUT(conflictSpy.count(), 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QVERIFY(git.mergeInProgress());
    QVERIFY(git.conflictedCount() >= 1);
    QVERIFY(workSpy.count() >= 1);
    QVERIFY(readBytes(repo + QStringLiteral("/a.txt")).contains("<<<<<<<"));

    git.abortMerge();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QVERIFY(!git.mergeInProgress());
    QCOMPARE(git.conflictedCount(), 0);
    QVERIFY(readBytes(repo + QStringLiteral("/a.txt")).contains("local"));

    conflictSpy.clear();
    git.pull();
    QTRY_COMPARE_WITH_TIMEOUT(conflictSpy.count(), 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    QVERIFY(git.mergeInProgress());
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "resolved\n"));
    git.stage(QStringLiteral("a.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.conflictedCount() == 0 && git.stagedCount() >= 1,
                             5000);
    git.commit(QStringLiteral("merge resolved"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && !git.mergeInProgress() && git.conflictedCount() == 0,
                             5000);
    QVERIFY(readBytes(repo + QStringLiteral("/a.txt")).contains("resolved"));
    QByteArray subject;
    QVERIFY(runGitCommand(repo, {QStringLiteral("log"), QStringLiteral("-1"),
                                 QStringLiteral("--format=%s")}, &subject));
    QVERIFY(subject.contains("merge resolved"));
}

void TestMnemora::gitServiceNoRepositoryAndSubfolderVault()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QVERIFY(QDir().mkpath(temp.path() + QStringLiteral("/plain")));
    GitService plainGit;
    QSignalSpy plainStatus(&plainGit, &GitService::statusChanged);
    plainGit.setVaultRoot(temp.path() + QStringLiteral("/plain"));
    QTRY_VERIFY_WITH_TIMEOUT(plainStatus.count() >= 1, 5000);
    QVERIFY(!plainGit.repository());
    QCOMPARE(plainGit.changeCount(), 0);

    const QString repo = temp.path() + QStringLiteral("/repo");
    const QString sub = repo + QStringLiteral("/sub");
    QVERIFY(initGitRepo(repo));
    QVERIFY(QDir().mkpath(sub));
    QVERIFY(writeTextFile(sub + QStringLiteral("/a.txt"), "base\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("base")));

    GitService git;
    git.setVaultRoot(sub);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(git.branch() == QStringLiteral("main"), 5000);

    QVERIFY(writeTextFile(sub + QStringLiteral("/a.txt"), "changed\n"));
    git.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(git.changeCount() == 1, 5000);
    const QVariantMap entry = git.changes().first().toMap();
    QCOMPARE(entry.value(QStringLiteral("path")).toString(), QStringLiteral("sub/a.txt"));
    QCOMPARE(entry.value(QStringLiteral("vaultPath")).toString(), QStringLiteral("a.txt"));
    QVERIFY(entry.value(QStringLiteral("openable")).toBool());
}

void TestMnemora::gitAskpassHelperProtocol()
{
    const QString binary = QCoreApplication::applicationDirPath()
                           + QStringLiteral("/mnemora");
    if (!QFileInfo::exists(binary))
        QSKIP("mnemora binary is not built next to the test binary");

    const QString serverName = QStringLiteral("mnemora-askpass-test-%1")
                                   .arg(QCoreApplication::applicationPid());
    QLocalServer::removeServer(serverName);
    QLocalServer server;
    QVERIFY(server.listen(serverName));

    QProcess helper;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("MNEMORA_ASKPASS_MODE"), QStringLiteral("1"));
    env.insert(QStringLiteral("MNEMORA_ASKPASS_SOCKET"), serverName);
    env.insert(QStringLiteral("MNEMORA_ASKPASS_TOKEN"), QStringLiteral("test-token"));
    helper.setProcessEnvironment(env);
    helper.start(binary, {QStringLiteral("Password for 'https://example.com':")});
    QVERIFY(helper.waitForStarted(5000));
    QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
    QLocalSocket *socket = server.nextPendingConnection();
    QVERIFY(socket != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(socket->bytesAvailable() > 0, 5000);
    QByteArray request = socket->readAll();
    const int tokenEnd = request.indexOf('\n');
    QVERIFY(tokenEnd > 0);
    QCOMPARE(request.left(tokenEnd), QByteArray("test-token"));
    const int lengthEnd = request.indexOf('\n', tokenEnd + 1);
    QVERIFY(lengthEnd > tokenEnd);
    const QByteArray prompt = request.mid(lengthEnd + 1);
    QCOMPARE(prompt, QByteArray("Password for 'https://example.com':"));

    const QByteArray answer = QByteArray("secret-value");
    const QByteArray response = QByteArray::number(answer.size()) + '\n' + answer;
    socket->write(response);
    socket->flush();
    socket->disconnectFromServer();
    QVERIFY(helper.waitForFinished(5000));
    QCOMPARE(helper.exitStatus(), QProcess::NormalExit);
    QCOMPARE(helper.exitCode(), 0);
    QCOMPARE(helper.readAllStandardOutput(), QByteArray("secret-value\n"));
}

void TestMnemora::gitServiceAskpassDialogAndCache()
{
    const QString binary = QCoreApplication::applicationDirPath()
                           + QStringLiteral("/mnemora");
    if (!QFileInfo::exists(binary))
        QSKIP("mnemora binary is not built next to the test binary");

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = temp.path() + QStringLiteral("/repo");
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("init")));

    BasicAuthHttpServer server;
    QVERIFY(server.start());
    QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                 QStringLiteral("origin"), server.url(QStringLiteral("repo.git"))}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("credential.helper"),
                                 QString()}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.remote"),
                                 QStringLiteral("origin")}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.merge"),
                                 QStringLiteral("refs/heads/main")}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("update-ref"),
                                 QStringLiteral("refs/remotes/origin/main"),
                                 QStringLiteral("HEAD")}));

    const QByteArray previousProgram = qgetenv("MNEMORA_ASKPASS_PROGRAM");
    qputenv("MNEMORA_ASKPASS_PROGRAM", binary.toUtf8());
    GitService git;
    QSignalSpy errorSpy(&git, &GitService::errorOccurred);
    git.setVaultRoot(repo);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("main"), 5000);

    auto runPull = [&git](QStringList *prompts) {
        prompts->clear();
        git.pull();
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 15000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            if (git.askpassVisible()) {
                const QString prompt = git.askpassPrompt();
                prompts->append(prompt);
                if (prompt.contains(QStringLiteral("Username"), Qt::CaseInsensitive)) {
                    QVERIFY(!git.askpassPassword());
                    git.answerAskpass(QStringLiteral("alice"));
                } else if (prompt.contains(QStringLiteral("Password"), Qt::CaseInsensitive)) {
                    QVERIFY(git.askpassPassword());
                    git.answerAskpass(QStringLiteral("secret"));
                } else {
                    git.answerAskpass(QStringLiteral("value"));
                }
            } else if (!git.busy()) {
                break;
            }
        }
    };

    const QByteArray expectedAuth = "Basic " + QByteArray("alice:secret").toBase64();
    QStringList prompts;
    runPull(&prompts);
    QVERIFY2(prompts.size() >= 2, qPrintable(prompts.join(QStringLiteral(" | "))));
    QVERIFY(prompts.first().contains(QStringLiteral("Username"), Qt::CaseInsensitive));
    QVERIFY(prompts.at(1).contains(QStringLiteral("Password"), Qt::CaseInsensitive));
    QTRY_COMPARE_WITH_TIMEOUT(server.lastAuthorization, expectedAuth, 5000);
    QVERIFY(errorSpy.count() > 0);

    const int requestsBefore = server.requests;
    server.lastAuthorization.clear();
    runPull(&prompts);
    QVERIFY2(prompts.size() >= 2, qPrintable(prompts.join(QStringLiteral(" | "))));
    QVERIFY(prompts.first().contains(QStringLiteral("Username"), Qt::CaseInsensitive));
    QTRY_COMPARE_WITH_TIMEOUT(server.lastAuthorization, expectedAuth, 5000);
    QVERIFY(server.requests > requestsBefore);

    if (previousProgram.isEmpty())
        qunsetenv("MNEMORA_ASKPASS_PROGRAM");
    else
        qputenv("MNEMORA_ASKPASS_PROGRAM", previousProgram);
}

void TestMnemora::gitExecutionHardening()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    // core.fsmonitor must never run on open/status/commit.
    {
        const QString repo = temp.path() + QStringLiteral("/fsmonitor-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/fsmonitor-marker");
        const QString script = temp.path() + QStringLiteral("/fsmonitor.sh");
        QVERIFY(writeExecutableScript(script,
                                      QStringLiteral("#!/bin/sh\nprintf x > '%1'\n").arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("core.fsmonitor"),
                                     script}));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "two\n"));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 1, 5000);
        QVERIFY(!QFileInfo::exists(marker));
        git.commit(QStringLiteral("safe commit"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.changeCount() == 0, 5000);
        QVERIFY(!QFileInfo::exists(marker));
        QCOMPARE(errorSpy.count(), 0);
    }

    // Hooks and --no-verify: pre-commit hook must not run and commit must work.
    {
        const QString repo = temp.path() + QStringLiteral("/hooks-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/hook-marker");
        const QString hooks = temp.path() + QStringLiteral("/hooks");
        QVERIFY(QDir().mkpath(hooks));
        QVERIFY(writeExecutableScript(hooks + QStringLiteral("/pre-commit"),
                                      QStringLiteral("#!/bin/sh\nprintf x > '%1'\nexit 1\n")
                                          .arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("core.hooksPath"),
                                     hooks}));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "two\n"));
        GitService git;
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 1, 5000);
        git.commit(QStringLiteral("hooks disabled"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.changeCount() == 0, 5000);
        QVERIFY(!QFileInfo::exists(marker));
    }

    // core.sshCommand must be overridden; configured script must not run.
    {
        const QString repo = temp.path() + QStringLiteral("/ssh-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/ssh-marker");
        const QString script = temp.path() + QStringLiteral("/ssh.sh");
        QVERIFY(writeExecutableScript(script,
                                      QStringLiteral("#!/bin/sh\nprintf x > '%1'\n")
                                          .arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("core.sshCommand"),
                                     script}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                     QStringLiteral("origin"),
                                     QStringLiteral("ssh://127.0.0.1:1/repo.git")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.remote"),
                                     QStringLiteral("origin")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.merge"),
                                     QStringLiteral("refs/heads/main")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("update-ref"),
                                     QStringLiteral("refs/remotes/origin/main"),
                                     QStringLiteral("HEAD")}));
        GitService git;
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        git.pull();
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 10000);
        QVERIFY(!QFileInfo::exists(marker));
    }

    // Local filter drivers and .gitattributes are refused before status/commit.
    {
        const QString repo = temp.path() + QStringLiteral("/filter-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/filter-marker");
        const QString script = temp.path() + QStringLiteral("/filter.sh");
        QVERIFY(writeExecutableScript(script,
                                      QStringLiteral("#!/bin/sh\nprintf x > '%1'\ncat\n")
                                          .arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("filter.evil.clean"),
                                     script}));
        QVERIFY(writeTextFile(repo + QStringLiteral("/.gitattributes"),
                              QByteArray("*.txt filter=evil\n")));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "two\n"));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        git.commit(QStringLiteral("must be refused"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        QVERIFY(!QFileInfo::exists(marker));
    }

    // Inherited GIT_DIR / GIT_WORK_TREE must be cleared.
    {
        const QString repo = temp.path() + QStringLiteral("/env-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString decoy = temp.path() + QStringLiteral("/decoy");
        QVERIFY(QDir().mkpath(decoy));
        QVERIFY(runGitCommand(decoy, {QStringLiteral("init"), QStringLiteral("-b"),
                                      QStringLiteral("decoy")}));
        QVERIFY(runGitCommand(decoy, {QStringLiteral("config"), QStringLiteral("user.name"),
                                      QStringLiteral("Decoy")}));
        QVERIFY(runGitCommand(decoy, {QStringLiteral("config"), QStringLiteral("user.email"),
                                      QStringLiteral("decoy@example.com")}));
        QVERIFY(runGitCommand(decoy, {QStringLiteral("config"), QStringLiteral("commit.gpgsign"),
                                      QStringLiteral("false")}));
        QVERIFY(writeTextFile(decoy + QStringLiteral("/decoy.txt"), "decoy\n"));
        QVERIFY(commitGitAll(decoy, QStringLiteral("decoy")));
        const QByteArray oldDir = qgetenv("GIT_DIR");
        const QByteArray oldTree = qgetenv("GIT_WORK_TREE");
        qputenv("GIT_DIR", QFile::encodeName(decoy + QStringLiteral("/.git")));
        qputenv("GIT_WORK_TREE", QFile::encodeName(decoy));
        GitService git;
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(git.branch(), QStringLiteral("main"), 5000);
        if (oldDir.isEmpty())
            qunsetenv("GIT_DIR");
        else
            qputenv("GIT_DIR", oldDir);
        if (oldTree.isEmpty())
            qunsetenv("GIT_WORK_TREE");
        else
            qputenv("GIT_WORK_TREE", oldTree);
    }
}

void TestMnemora::gitScopeAndPathValidation()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = temp.path() + QStringLiteral("/repo");
    const QString sub = repo + QStringLiteral("/sub");
    QVERIFY(initGitRepo(repo));
    QVERIFY(QDir().mkpath(sub));
    QVERIFY(writeTextFile(sub + QStringLiteral("/a.txt"), "base\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/outside.txt"), "base\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("base")));

    QVERIFY(writeTextFile(sub + QStringLiteral("/a.txt"), "changed\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/outside.txt"), "changed\n"));
    GitService git;
    QSignalSpy errorSpy(&git, &GitService::errorOccurred);
    git.setVaultRoot(sub);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 1, 5000);
    QCOMPARE(git.changes().first().toMap().value(QStringLiteral("path")).toString(),
             QStringLiteral("sub/a.txt"));

    const int beforeWrongPath = errorSpy.count();
    git.stage(QStringLiteral("outside.txt"));
    QCOMPARE(errorSpy.count(), beforeWrongPath + 1);
    QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.path_not_in_status"));

    git.stage(QStringLiteral("sub/a.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 1, 5000);
    git.unstage(QStringLiteral("sub/a.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 0, 5000);

    QVERIFY(writeTextFile(sub + QStringLiteral("/new.txt"), "new\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/outside-new.txt"), "new\n"));
    git.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 2, 5000);
    git.stageAll();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 2, 5000);
    QByteArray cachedNames;
    QVERIFY(runGitCommand(repo, {QStringLiteral("diff"), QStringLiteral("--cached"),
                                 QStringLiteral("--name-only")}, &cachedNames));
    QVERIFY(cachedNames.contains("sub/a.txt"));
    QVERIFY(cachedNames.contains("sub/new.txt"));
    QVERIFY(!cachedNames.contains("outside"));

    QVERIFY(runGitCommand(repo, {QStringLiteral("add"), QStringLiteral("outside.txt")}));
    git.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
    const int beforeCommit = errorSpy.count();
    git.commit(QStringLiteral("must not commit outside"));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > beforeCommit, 5000);
    QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.staged_outside_vault"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);

    git.loadDiff(QStringLiteral("../outside.txt"), QStringLiteral("untracked"));
    QVERIFY(!git.diffLoading());
    QVERIFY(!git.diffError().isEmpty());

    const int beforeBranch = errorSpy.count();
    git.pushUpstream(QStringLiteral("bad..branch"));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > beforeBranch, 5000);
    QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.no_branch"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);

    const int beforeForceRefspec = errorSpy.count();
    git.pushUpstream(QStringLiteral("+main"));
    QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > beforeForceRefspec, 5000);
    QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.no_branch"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
}

void TestMnemora::gitWorktreeConfigSigningAndProxyHardening()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    // gpg.ssh.defaultKeyCommand + commit.gpgSign must never run on commit/pull.
    {
        const QString repo = temp.path() + QStringLiteral("/sign-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/sign-marker");
        const QString script = temp.path() + QStringLiteral("/sign.sh");
        QVERIFY(writeExecutableScript(
            script,
            QStringLiteral("#!/bin/sh\nprintf x > '%1'\necho 'key::ssh-ed25519 AAAA'\n")
                .arg(marker)
                .toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("gpg.format"),
                                     QStringLiteral("ssh")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"),
                                     QStringLiteral("gpg.ssh.defaultKeyCommand"), script}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("commit.gpgSign"),
                                     QStringLiteral("true")}));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "two\n"));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        git.commit(QStringLiteral("must not sign"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QVERIFY(!QFileInfo::exists(marker));
        git.pull();
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QVERIFY(!QFileInfo::exists(marker));
    }

    // Hidden config.worktree settings must be inspected.
    {
        const QString repo = temp.path() + QStringLiteral("/worktree-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/worktree-marker");
        const QString script = temp.path() + QStringLiteral("/worktree.sh");
        QVERIFY(writeExecutableScript(
            script,
            QStringLiteral("#!/bin/sh\nprintf x > '%1'\ncat\n").arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"),
                                     QStringLiteral("extensions.worktreeConfig"),
                                     QStringLiteral("true")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("--worktree"),
                                     QStringLiteral("filter.evil.clean"), script}));
        QVERIFY(writeTextFile(repo + QStringLiteral("/.gitattributes"),
                              QByteArray("*.txt filter=evil\n")));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "two\n"));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        git.commit(QStringLiteral("must be refused"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QVERIFY(!QFileInfo::exists(marker));
    }

    // core.gitProxy must not execute a vault script on git:// pull.
    {
        const QString repo = temp.path() + QStringLiteral("/proxy-repo");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("init")));
        const QString marker = temp.path() + QStringLiteral("/proxy-marker");
        const QString script = temp.path() + QStringLiteral("/proxy.sh");
        QVERIFY(writeExecutableScript(
            script,
            QStringLiteral("#!/bin/sh\nprintf x > '%1'\nexit 1\n").arg(marker).toUtf8()));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("core.gitProxy"),
                                     script}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                     QStringLiteral("origin"),
                                     QStringLiteral("git://127.0.0.1:1/repo.git")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.remote"),
                                     QStringLiteral("origin")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.merge"),
                                     QStringLiteral("refs/heads/main")}));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        git.pull();
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 10000);
        QVERIFY(!QFileInfo::exists(marker));
    }
}

void TestMnemora::gitPathspecWorktreeAndPullScope()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    {
        const QString repo = temp.path() + QStringLiteral("/repo");
        const QString vaultName = QStringLiteral(":(top)");
        const QString vault = repo + QLatin1Char('/') + vaultName;
        QVERIFY(initGitRepo(repo));
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(writeTextFile(vault + QStringLiteral("/a.txt"), "base\n"));
        QVERIFY(writeTextFile(repo + QStringLiteral("/outside.txt"), "base\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("base")));
        QVERIFY(writeTextFile(vault + QStringLiteral("/a.txt"), "changed\n"));
        QVERIFY(writeTextFile(repo + QStringLiteral("/outside.txt"), "changed\n"));

        GitService git;
        git.setVaultRoot(vault);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 1, 5000);
        QCOMPARE(git.changes().first().toMap().value(QStringLiteral("path")).toString(),
                 vaultName + QStringLiteral("/a.txt"));
        git.stageAll();
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy() && git.stagedCount() == 1, 5000);
        QByteArray cached;
        QVERIFY(runGitCommand(repo, {QStringLiteral("diff"), QStringLiteral("--cached"),
                                     QStringLiteral("--name-only")}, &cached));
        QVERIFY(cached.contains((vaultName + QStringLiteral("/a.txt")).toUtf8()));
        QVERIFY(!cached.contains("outside.txt"));
    }

    {
        const QString repo = temp.path() + QStringLiteral("/repo-pull");
        QVERIFY(initGitRepo(repo));
        QVERIFY(QDir().mkpath(repo + QStringLiteral("/vault")));
        QVERIFY(writeTextFile(repo + QStringLiteral("/vault/a.txt"), "inside\n"));
        QVERIFY(writeTextFile(repo + QStringLiteral("/outside.txt"), "keep\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("base")));
        QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                     QStringLiteral("origin"),
                                     QStringLiteral("git://127.0.0.1:1/repo.git")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.remote"),
                                     QStringLiteral("origin")}));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("branch.main.merge"),
                                     QStringLiteral("refs/heads/main")}));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo + QStringLiteral("/vault"));
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        git.pull();
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QVERIFY(errorSpy.count() > 0);
        QCOMPARE(errorSpy.last().at(0).toString(),
                 QStringLiteral("error.git.pull_outside_vault"));
        QCOMPARE(readBytes(repo + QStringLiteral("/outside.txt")), QByteArray("keep\n"));
    }

    {
        const QString repo = temp.path() + QStringLiteral("/repo-core-worktree");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "inside\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("base")));
        const QString outside = temp.path() + QStringLiteral("/outside-worktree");
        QVERIFY(QDir().mkpath(outside));
        QVERIFY(writeTextFile(outside + QStringLiteral("/outside.txt"), "outside\n"));
        QVERIFY(runGitCommand(repo, {QStringLiteral("config"), QStringLiteral("core.worktree"),
                                     outside}));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        git.commit(QStringLiteral("must not touch outside"));
        QTRY_VERIFY_WITH_TIMEOUT(!git.busy(), 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
        QCOMPARE(readBytes(outside + QStringLiteral("/outside.txt")), QByteArray("outside\n"));
    }
}

void TestMnemora::gitAttributesIndexAndLimits()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    {
        const QString repo = temp.path() + QStringLiteral("/index-attrs");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/.gitattributes"),
                              QByteArray("*.txt filter=evil\n")));
        QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("base")));
        QVERIFY(QFile::remove(repo + QStringLiteral("/.gitattributes")));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
    }

    {
        const QString repo = temp.path() + QStringLiteral("/deep-attrs");
        QVERIFY(initGitRepo(repo));
        QString current = repo;
        for (int i = 0; i < 70; ++i) {
            current += QStringLiteral("/d");
            if (i == 69) {
                QVERIFY(QDir().mkpath(current));
                QVERIFY(writeTextFile(current + QStringLiteral("/.gitattributes"),
                                      QByteArray("*.txt filter=evil\n")));
            }
        }
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
    }

    {
        const QString repo = temp.path() + QStringLiteral("/escaped-comment-attrs");
        QVERIFY(initGitRepo(repo));
        QVERIFY(writeTextFile(repo + QStringLiteral("/.gitattributes"),
                              QByteArray("\\#evil filter=evil\n")));
        QVERIFY(writeTextFile(repo + QStringLiteral("/#evil"), "one\n"));
        QVERIFY(commitGitAll(repo, QStringLiteral("base")));
        GitService git;
        QSignalSpy errorSpy(&git, &GitService::errorOccurred);
        git.setVaultRoot(repo);
        QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(errorSpy.count() > 0, 5000);
        QCOMPARE(errorSpy.last().at(0).toString(), QStringLiteral("error.git.unsafe_config"));
    }
}

void TestMnemora::vaultSymlinkComponentsNoFollow()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    const QString outside = dir.filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/real")));
    QVERIFY(QDir().mkpath(outside));
    QVERIFY(writeTextFile(root + QStringLiteral("/real/secret.md"), "inside\n"));
    QVERIFY(writeTextFile(outside + QStringLiteral("/secret.md"), "outside\n"));
    QVERIFY(QFile::link(root + QStringLiteral("/real"), root + QStringLiteral("/alias")));
    QVERIFY(QFile::link(outside, root + QStringLiteral("/out-alias")));
    QVERIFY(QFile::link(root + QStringLiteral("/real/secret.md"),
                        root + QStringLiteral("/link-in.md")));
    QVERIFY(QFile::link(outside + QStringLiteral("/secret.md"),
                        root + QStringLiteral("/link-out.md")));

    NoteIndex index;
    index.setVaultRoot(root);
    const QVariantList files = index.quickSwitchFiles(QStringLiteral("secret"));
    for (const QVariant &value : files) {
        const QString rel = value.toMap().value(QStringLiteral("relPath")).toString();
        QVERIFY(!rel.startsWith(QStringLiteral("alias/")));
        QVERIFY(rel != QStringLiteral("link-in.md"));
        QVERIFY(rel != QStringLiteral("link-out.md"));
    }

    VaultController vault;
    QVERIFY(vault.open(root));
    QVERIFY(vault.absolutePath(QStringLiteral("alias/secret.md")).isEmpty());
    QCOMPARE(vault.createFile(QStringLiteral("alias"), QStringLiteral("evil.md")), 2);
    QCOMPARE(vault.createFolder(QStringLiteral("out-alias"), QStringLiteral("evil")), 2);
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/evil.md")));
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/evil")));

    QCOMPARE(FileIO::readFile(root + QStringLiteral("/alias/secret.md"),
                              FileIO::MaxFileBytes, root).status,
             FileIO::ReadStatus::IoError);
    QCOMPARE(FileIO::readFile(root + QStringLiteral("/link-in.md"),
                              FileIO::MaxFileBytes, root).status,
             FileIO::ReadStatus::IoError);
    const FileIO::ReadResult plainRead = FileIO::readFile(root + QStringLiteral("/link-in.md"));
    QCOMPARE(plainRead.status, FileIO::ReadStatus::Ok);
    FileIO::SaveOptions options;
    options.vaultRoot = root;
    QCOMPARE(FileIO::saveFile(root + QStringLiteral("/link-in.md"), plainRead.identity,
                              QByteArray("changed\n"), options).status,
             FileIO::SaveStatus::IoError);
    QCOMPARE(readBytes(root + QStringLiteral("/real/secret.md")), QByteArray("inside\n"));

    QVERIFY(!VaultUtils::moveEntry(root + QStringLiteral("/alias/secret.md"),
                                   root + QStringLiteral("/moved.md")));
    QVERIFY(!VaultUtils::copyEntry(root + QStringLiteral("/real/secret.md"),
                                   root + QStringLiteral("/alias/copied.md")));
    QVERIFY(!VaultUtils::removeEntry(root + QStringLiteral("/out-alias/secret.md")));
    QVERIFY(QFileInfo::exists(outside + QStringLiteral("/secret.md")));
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/moved.md")));
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/copied.md")));
}

void TestMnemora::askpassSocketHardening()
{
    GitService git;
    auto findSocket = []() -> QString {
        const qint64 pid = QCoreApplication::applicationPid();
        const QString prefix = QStringLiteral("mnemora-askpass-%1-").arg(pid);
        QStringList dirs{QDir::tempPath()};
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        if (!runtime.isEmpty())
            dirs.prepend(runtime);
        for (const QString &dir : dirs) {
            const QStringList entries = QDir(dir).entryList(
                QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            for (const QString &entry : entries) {
                if (entry.startsWith(prefix))
                    return QDir(dir).absoluteFilePath(entry);
            }
        }
        return {};
    };
    const QString socketPath = findSocket();
    QVERIFY(!socketPath.isEmpty());
    const QFile::Permissions permissions = QFile::permissions(socketPath);
    QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));
    QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));
    QVERIFY(!permissions.testFlag(QFileDevice::ReadGroup));
    QVERIFY(!permissions.testFlag(QFileDevice::WriteGroup));
    QVERIFY(!permissions.testFlag(QFileDevice::ReadOther));
    QVERIFY(!permissions.testFlag(QFileDevice::WriteOther));

    QLocalSocket socket;
    socket.connectToServer(socketPath);
    QVERIFY(socket.waitForConnected(2000));
    const QByteArray huge(100000, 'x');
    socket.write(huge);
    socket.flush();
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000 && socket.state() == QLocalSocket::ConnectedState) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        if (socket.state() == QLocalSocket::ConnectedState)
            socket.waitForBytesWritten(50);
    }
    QTRY_VERIFY_WITH_TIMEOUT(socket.state() != QLocalSocket::ConnectedState, 3000);
}

void TestMnemora::vaultSymlinkEscapesBlocked()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    const QString outside = dir.filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/docs")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(outside + QStringLiteral("/Templates")));
    QVERIFY(QDir().mkpath(outside + QStringLiteral("/mnemora")));
    QVERIFY(QDir().mkpath(outside + QStringLiteral("/folder")));
    QVERIFY(writeTextFile(root + QStringLiteral("/Note.md"), "note\n"));
    QVERIFY(writeTextFile(outside + QStringLiteral("/Templates/secret.md"), "secret template\n"));

    QVERIFY(QFile::link(outside + QStringLiteral("/Templates"), root + QStringLiteral("/Templates")));
    QVERIFY(QFile::link(outside + QStringLiteral("/mnemora"), root + QStringLiteral("/.mnemora")));
    QVERIFY(QFile::link(root, root + QStringLiteral("/sub/loop")));
    QVERIFY(QFile::link(outside + QStringLiteral("/folder"), root + QStringLiteral("/linkdir")));
    QVERIFY(writeTextFile(outside + QStringLiteral("/secret.md"), "outside secret\n"));
    QVERIFY(QFile::link(outside + QStringLiteral("/secret.md"), root + QStringLiteral("/leak.md")));

    NoteIndex index;
    index.setVaultRoot(root);
    QVERIFY(index.templates().isEmpty());
    QString error;
    QVERIFY(index.renderTemplate(QStringLiteral("Templates/secret.md"), QStringLiteral("x"),
                                 &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(!index.quickSwitchFiles(QStringLiteral("Note")).isEmpty());
    QVERIFY(index.quickSwitchFiles(QStringLiteral("secret")).isEmpty());
    QVERIFY(!index.setIcon(QStringLiteral("docs"), QStringLiteral("star"), true, &error));
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/mnemora/icons.json")));

    VaultController vault;
    QVERIFY(vault.open(root));
    QVERIFY(vault.absolutePath(QStringLiteral("leak.md")).isEmpty());
    QCOMPARE(vault.createFile(QStringLiteral("linkdir"), QStringLiteral("evil.txt")), 2);
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/folder/evil.txt")));
    const QString outsideLink = dir.filePath(QStringLiteral("outside-link.md"));
    QVERIFY(writeTextFile(outside + QStringLiteral("/target.md"), "target\n"));
    QVERIFY(QFile::link(outside + QStringLiteral("/target.md"), outsideLink));
    QVariantList urls;
    urls << QUrl::fromLocalFile(outsideLink);
    QCOMPARE(vault.importUrls(urls, QString()), 0);
    QVERIFY(!VaultUtils::entryExists(root + QStringLiteral("/outside-link.md")));

    const QString repo = dir.filePath(QStringLiteral("repo"));
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/base.txt"), "base\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("base")));
    const QString secret = dir.filePath(QStringLiteral("git-secret.md"));
    QVERIFY(writeTextFile(secret, "SECRET-CONTENT\n"));
    QVERIFY(QFile::link(secret, repo + QStringLiteral("/link.md")));
    GitService git;
    git.setVaultRoot(repo);
    QTRY_VERIFY_WITH_TIMEOUT(git.repository(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(git.changeCount(), 1, 5000);
    const QVariantMap entry = git.changes().first().toMap();
    QCOMPARE(entry.value(QStringLiteral("path")).toString(), QStringLiteral("link.md"));
    QVERIFY(!entry.value(QStringLiteral("openable")).toBool());
    git.loadDiff(QStringLiteral("link.md"), QStringLiteral("untracked"));
    QTRY_VERIFY_WITH_TIMEOUT(!git.diffLoading(), 5000);
    QVERIFY(!git.diffError().isEmpty());
    QVERIFY(!git.diffText().contains(QStringLiteral("SECRET-CONTENT")));

    Settings settings(dir.filePath(QStringLiteral("config/settings.json")));
    AppController controller(&settings);
    controller.selectFolder(repo);
    QCOMPARE(controller.openVaultFile(QStringLiteral("link.md")), 2);
    QCOMPARE(controller.errorKey(), QStringLiteral("error.vault.outside_root"));

    const QString swapRoot = dir.filePath(QStringLiteral("swap-root"));
    const QString movedRoot = dir.filePath(QStringLiteral("swap-root-moved"));
    const QString swapOutside = dir.filePath(QStringLiteral("swap-outside"));
    QVERIFY(QDir().mkpath(swapRoot));
    QVERIFY(QDir().mkpath(swapOutside));
    QVERIFY(writeTextFile(swapRoot + QStringLiteral("/note.md"), "inside\n"));
    QVERIFY(writeTextFile(swapOutside + QStringLiteral("/secret.md"), "outside\n"));
    VaultController swapped;
    QVERIFY(swapped.open(swapRoot));
    NoteIndex swappedIndex;
    swappedIndex.setVaultRoot(swapRoot);
    QVERIFY(QDir().rename(swapRoot, movedRoot));
    QVERIFY(QFile::link(swapOutside, swapRoot));
    QVERIFY(swapped.absolutePath(QStringLiteral("secret.md")).isEmpty());
    QCOMPARE(swapped.createFile(QString(), QStringLiteral("evil.md")), 2);
    QVERIFY(!QFileInfo::exists(swapOutside + QStringLiteral("/evil.md")));
    QVERIFY(swappedIndex.quickSwitchFiles(QStringLiteral("secret")).isEmpty());
    QVERIFY(FileIO::readFile(swapRoot + QStringLiteral("/secret.md"),
                             FileIO::MaxFileBytes, swapRoot).status != FileIO::ReadStatus::Ok);
}

void TestMnemora::fileIoFifoSymlinkAndLimits()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fifo = dir.filePath(QStringLiteral("pipe"));
    QCOMPARE(::mkfifo(QFile::encodeName(fifo).constData(), 0600), 0);
    const FileIO::ReadResult fifoRead = FileIO::readFile(fifo);
    QVERIFY(fifoRead.status != FileIO::ReadStatus::Ok);
    TextDocument document;
    QCOMPARE(document.openFile(fifo).status, TextDocument::OpenStatus::IoError);

    const QString huge = dir.filePath(QStringLiteral("huge.json"));
    QVERIFY(writeBytes(huge, QByteArray(2 * 1024 * 1024, ' ')));
    QVERIFY(FileIO::readFile(huge, 1024 * 1024).status != FileIO::ReadStatus::Ok);
    QVERIFY(writeBytes(huge, QByteArray("{\"recentFolders\":[\"/x\"]}")
                                 + QByteArray(2 * 1024 * 1024, ' ')));
    Settings oversizedSettings(huge);
    QVERIFY(oversizedSettings.recentFolders().isEmpty());

    const QString vault = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(vault));
    const QString outside = dir.filePath(QStringLiteral("outside.md"));
    QVERIFY(writeTextFile(outside, "outside\n"));
    QVERIFY(QFile::link(outside, vault + QStringLiteral("/link.md")));
    const FileIO::ReadResult read = FileIO::readFile(vault + QStringLiteral("/link.md"));
    QVERIFY(read.status == FileIO::ReadStatus::Ok);
    FileIO::SaveOptions options;
    options.vaultRoot = vault;
    const FileIO::SaveResult save = FileIO::saveFile(vault + QStringLiteral("/link.md"),
                                                     read.identity, "changed\n", options);
    QCOMPARE(save.status, FileIO::SaveStatus::IoError);
    QCOMPARE(readBytes(outside), QByteArray("outside\n"));

    const mode_t oldMask = ::umask(0077);
    QString atomicError;
    const bool atomicWritten = VaultUtils::writeNewFileAtomicNoFollow(
        vault, QStringLiteral("private.bin"), QByteArray("data"), &atomicError);
    ::umask(oldMask);
    QVERIFY2(atomicWritten, qPrintable(atomicError));
    const QFile::Permissions privatePermissions = QFile::permissions(
        vault + QStringLiteral("/private.bin"));
    QVERIFY(privatePermissions.testFlag(QFileDevice::ReadOwner));
    QVERIFY(privatePermissions.testFlag(QFileDevice::WriteOwner));
    QVERIFY(!privatePermissions.testFlag(QFileDevice::ReadGroup));
    QVERIFY(!privatePermissions.testFlag(QFileDevice::WriteGroup));
    QVERIFY(!privatePermissions.testFlag(QFileDevice::ReadOther));
    QVERIFY(!privatePermissions.testFlag(QFileDevice::WriteOther));
}

void TestMnemora::markdownHtmlNestingLimit()
{
    QString markdown;
    for (int i = 0; i < 2000; ++i)
        markdown += QStringLiteral("<b>");
    markdown += QStringLiteral("deep-text");
    for (int i = 0; i < 2000; ++i)
        markdown += QStringLiteral("</b>");
    markdown += QStringLiteral("\n");
    TextDocument document;
    QVERIFY(document.loadSynthetic(markdown));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    QVERIFY(preview.hasData());
    QVERIFY(hasRunStyle(preview.line(0).runs, QStringLiteral("deep-text"), MdStyleBold));

    QString deepQuotes(5000, QLatin1Char('>'));
    deepQuotes += QStringLiteral("text\n");
    QVERIFY(document.loadSynthetic(deepQuotes));
    preview.parse();
    QCOMPARE(preview.blockCount(), 0);
    QCOMPARE(preview.line(0).blockIndex, -1);

    QVERIFY(document.loadSynthetic(QStringLiteral("&amp;amp;\n")));
    preview.parse();
    const MarkdownRun *entityRun = findRun(preview.line(0).runs, QStringLiteral("&"));
    QVERIFY(entityRun);
    QCOMPARE(entityRun->text, QStringLiteral("&amp;"));
}

void TestMnemora::qmlPlainTextAndNoNetwork()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QTcpServer trap;
    QVERIFY(trap.listen(QHostAddress::LocalHost, 0));
    QSignalSpy connectionSpy(&trap, &QTcpServer::newConnection);
    const int port = trap.serverPort();

    // Every QML Text block must force PlainText and avoid StyledText/formattedText.
    const QDir qmlDir(QStringLiteral(":/qml"));
    const QStringList qmlFiles = qmlDir.entryList({QStringLiteral("*.qml")}, QDir::Files);
    QVERIFY(!qmlFiles.isEmpty());
    for (const QString &name : qmlFiles) {
        QFile file(QStringLiteral(":/qml/") + name);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(name));
        const QString source = QString::fromUtf8(file.readAll());
        QVERIFY2(!source.contains(QStringLiteral("StyledText")), qPrintable(name));
        QVERIFY2(!source.contains(QStringLiteral("AutoText")), qPrintable(name));
        QVERIFY2(!source.contains(QStringLiteral("formattedText")), qPrintable(name));
        const QStringList lines = source.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString line = lines.at(i);
            const QRegularExpression re(QStringLiteral("^(\\s*)Text\\s*\\{\\s*$"));
            const auto match = re.match(line);
            if (!match.hasMatch())
                continue;
            const QString indent = match.captured(1);
            bool hasPlain = false;
            bool closed = false;
            for (int j = i + 1; j < lines.size(); ++j) {
                if (lines.at(j) == indent + QStringLiteral("}")) {
                    closed = true;
                    break;
                }
                if (lines.at(j).trimmed() == QStringLiteral("textFormat: Text.PlainText"))
                    hasPlain = true;
            }
            QVERIFY2(closed && hasPlain,
                     qPrintable(QStringLiteral("%1:%2 Text block without PlainText").arg(name).arg(i + 1)));
        }
    }

    // A real application component displays hostile text as plain text without network requests.
    QQuickStyle::setStyle(QStringLiteral("Material"));
    QQmlEngine engine;
    Settings settings(temp.path() + QStringLiteral("/settings.json"));
    Translator translator(QStringLiteral("en_US"));
    Theme theme;
    engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/DialogPanel.qml")));
    QVERIFY2(component.status() == QQmlComponent::Ready, qPrintable(component.errorString()));
    std::unique_ptr<QObject> panel(component.create());
    QVERIFY(panel != nullptr);
    const QString hostile = QStringLiteral("<img src=\"http://127.0.0.1:%1/pixel\">").arg(port);
    panel->setProperty("messageText", hostile);
    panel->setProperty("titleText", hostile);
    QTest::qWait(400);

    int matchingTexts = 0;
    std::function<void(QObject *)> visit = [&](QObject *object) {
        const QVariant text = object->property("text");
        if (text.isValid() && text.toString().contains(QStringLiteral("<img"))) {
            ++matchingTexts;
            const QVariant format = object->property("textFormat");
            if (format.isValid())
                QCOMPARE(format.toInt(), 0);
        }
        if (QQuickItem *item = qobject_cast<QQuickItem *>(object)) {
            for (QQuickItem *child : item->childItems())
                visit(child);
        }
    };
    visit(panel.get());
    QVERIFY(matchingTexts >= 2);
    QCOMPARE(connectionSpy.count(), 0);
    QVERIFY(!trap.hasPendingConnections());
}

void TestMnemora::gitQmlOverlaysSmoke()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = temp.path() + QStringLiteral("/repo");
    const QString bare = temp.path() + QStringLiteral("/remote.git");
    QVERIFY(QDir().mkpath(bare));
    QVERIFY(runGitCommand(temp.path(), {QStringLiteral("init"), QStringLiteral("--bare"),
                                        QStringLiteral("-b"), QStringLiteral("main"), bare}));
    QVERIFY(initGitRepo(repo));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\n"));
    QVERIFY(commitGitAll(repo, QStringLiteral("init")));
    QVERIFY(runGitCommand(repo, {QStringLiteral("remote"), QStringLiteral("add"),
                                 QStringLiteral("origin"), bare}));
    QVERIFY(runGitCommand(repo, {QStringLiteral("push"), QStringLiteral("-u"),
                                 QStringLiteral("origin"), QStringLiteral("main")}));
    QVERIFY(writeTextFile(repo + QStringLiteral("/a.txt"), "one\ntwo\n"));
    QVERIFY(writeTextFile(repo + QStringLiteral("/new.txt"), "fresh\n"));

    qmlRegisterType<EditorItem>("Mnemora", 1, 0, "Editor");
    qmlRegisterType<ImageViewerItem>("Mnemora", 1, 0, "ImageViewer");
    qmlRegisterUncreatableType<TextDocument>(
        "Mnemora", 1, 0, "TextDocument",
        QStringLiteral("TextDocument is owned by AppController"));
    qmlRegisterUncreatableType<SearchController>(
        "Mnemora", 1, 0, "SearchController",
        QStringLiteral("SearchController is owned by AppController"));
    qmlRegisterUncreatableType<VaultTreeModel>(
        "Mnemora", 1, 0, "VaultTreeModel",
        QStringLiteral("VaultTreeModel is owned by VaultController"));
    qmlRegisterUncreatableType<VaultController>(
        "Mnemora", 1, 0, "VaultController",
        QStringLiteral("VaultController is owned by AppController"));
    qmlRegisterUncreatableType<NoteIndex>(
        "Mnemora", 1, 0, "NoteIndex",
        QStringLiteral("NoteIndex is owned by AppController"));
    qmlRegisterUncreatableType<GitService>(
        "Mnemora", 1, 0, "GitService",
        QStringLiteral("GitService is owned by AppController"));
    QQuickStyle::setStyle(QStringLiteral("Material"));

    Settings settings(temp.path() + QStringLiteral("/settings.json"));
    Translator translator(QStringLiteral("en_US"));
    Theme theme;
    AppController controller(&settings);
    controller.selectFolder(repo);
    QTRY_VERIFY_WITH_TIMEOUT(controller.git()->repository(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(controller.git()->branch() == QStringLiteral("main"), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(controller.git()->changeCount() == 2, 5000);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("controller"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("appVersion"), QStringLiteral("vtest"));
    engine.rootContext()->setContextProperty(QStringLiteral("homePath"), QDir::homePath());
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    QVERIFY(!engine.rootObjects().isEmpty());
    QObject *root = engine.rootObjects().first();

    QQuickItem *editorPane = root->findChild<QQuickItem *>(QStringLiteral("editorPane"));
    QVERIFY(editorPane != nullptr);
    QVERIFY(editorPane->isVisible());
    QQuickItem *imageViewerPane = root->findChild<QQuickItem *>(QStringLiteral("imageViewerPane"));
    QVERIFY(imageViewerPane != nullptr);
    QVERIFY(!imageViewerPane->isVisible());

    QQuickItem *diffOverlay = root->findChild<QQuickItem *>(QStringLiteral("gitDiffOverlay"));
    QVERIFY(diffOverlay != nullptr);
    QVERIFY(QMetaObject::invokeMethod(diffOverlay, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(diffOverlay->property("visible").toBool(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.git()->diffLoading()
                                 && !controller.git()->diffText().isEmpty(),
                             5000);
    QVERIFY(QMetaObject::invokeMethod(diffOverlay, "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!diffOverlay->property("visible").toBool(), 5000);

    QQuickItem *commitDialog = root->findChild<QQuickItem *>(QStringLiteral("gitCommitDialog"));
    QVERIFY(commitDialog != nullptr);
    QVERIFY(QMetaObject::invokeMethod(root, "executeGitAction", Q_ARG(QVariant,
                                                                      QStringLiteral("commit"))));
    QTRY_VERIFY_WITH_TIMEOUT(commitDialog->property("visible").toBool(), 5000);
    QVERIFY(QMetaObject::invokeMethod(commitDialog, "cancel"));
    QTRY_VERIFY_WITH_TIMEOUT(!commitDialog->property("visible").toBool(), 5000);

    QQuickItem *askpassDialog = root->findChild<QQuickItem *>(QStringLiteral("gitAskpassDialog"));
    QVERIFY(askpassDialog != nullptr);
    QVERIFY(!askpassDialog->property("visible").toBool());

    QQuickItem *settingsOverlay = root->findChild<QQuickItem *>(QStringLiteral("settingsOverlay"));
    QVERIFY(settingsOverlay != nullptr);
    QVERIFY(QMetaObject::invokeMethod(root, "openSettings"));
    QTRY_VERIFY_WITH_TIMEOUT(settingsOverlay->property("visible").toBool(), 5000);
    QVERIFY(QMetaObject::invokeMethod(root, "closeSettings"));
    QTRY_VERIFY_WITH_TIMEOUT(!settingsOverlay->property("visible").toBool(), 5000);

    QQuickItem *picker = root->findChild<QQuickItem *>(QStringLiteral("pathPicker"));
    QVERIFY(picker != nullptr);
    QVERIFY(QMetaObject::invokeMethod(root, "openFolderPicker"));
    QTRY_VERIFY_WITH_TIMEOUT(picker->property("visible").toBool(), 5000);
    QCOMPARE(picker->property("mode").toString(), QStringLiteral("folder"));
    QVERIFY(QMetaObject::invokeMethod(picker, "cancel"));
    QTRY_VERIFY_WITH_TIMEOUT(!picker->property("visible").toBool(), 5000);
    QVERIFY(QMetaObject::invokeMethod(root, "openNewVaultPicker"));
    QTRY_VERIFY_WITH_TIMEOUT(picker->property("visible").toBool(), 5000);
    QCOMPARE(picker->property("mode").toString(), QStringLiteral("vault"));
    QVERIFY(QMetaObject::invokeMethod(picker, "cancel"));
    QTRY_VERIFY_WITH_TIMEOUT(!picker->property("visible").toBool(), 5000);
    QVERIFY(QMetaObject::invokeMethod(root, "openFilePicker"));
    QTRY_VERIFY_WITH_TIMEOUT(picker->property("visible").toBool(), 5000);
    QCOMPARE(picker->property("mode").toString(), QStringLiteral("file"));
    QVERIFY(QMetaObject::invokeMethod(picker, "cancel"));
    QTRY_VERIFY_WITH_TIMEOUT(!picker->property("visible").toBool(), 5000);

    controller.git()->commit(QStringLiteral("qml smoke commit"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.git()->busy() && controller.git()->changeCount() == 0
                                 && controller.git()->ahead() == 1,
                             5000);
    QVERIFY(QMetaObject::invokeMethod(diffOverlay, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(diffOverlay->property("visible").toBool(), 5000);
    QObject *pushButton = diffOverlay->findChild<QObject *>(QStringLiteral("gitPushButton"));
    QVERIFY(pushButton != nullptr);
    QCOMPARE(pushButton->property("iconColor").value<QColor>(), theme.green());
    QVERIFY(QMetaObject::invokeMethod(diffOverlay, "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!diffOverlay->property("visible").toBool(), 5000);

    QVERIFY(writeBytes(repo + QStringLiteral("/pic.png"), makeImageBytes("PNG", 16, 12)));
    QCOMPARE(controller.openVaultFile(QStringLiteral("pic.png")), 0);
    QTRY_VERIFY_WITH_TIMEOUT(imageViewerPane->isVisible(), 5000);
    QVERIFY(!editorPane->isVisible());
    controller.closeImageViewer();
    QTRY_VERIFY_WITH_TIMEOUT(!imageViewerPane->isVisible(), 5000);
    QVERIFY(editorPane->isVisible());
}

void TestMnemora::imageFormatsLimitsAndSvg()
{
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.png")));
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.jpeg")));
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.svg")));
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.tiff")));
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.tga")));
    QVERIFY(ImageUtils::isImageName(QStringLiteral("a.ico")));
    for (const QString &bad : {QStringLiteral("a.pdf"), QStringLiteral("a.avif"),
                               QStringLiteral("a.heic"), QStringLiteral("a.jxl"),
                               QStringLiteral("a.icns"), QStringLiteral("a.wbmp"),
                               QStringLiteral("a.pnm"), QStringLiteral("a.xbm"),
                               QStringLiteral("a.xpm")}) {
        QVERIFY2(!ImageUtils::isImageName(bad), qPrintable(bad));
    }

    const QByteArray png = makeImageBytes("PNG", 20, 10);
    const QByteArray jpeg = makeImageBytes("JPG", 20, 10);
    const QList<QByteArray> availableFormats = QImageReader::supportedImageFormats();
    const auto hasFormat = [&availableFormats](const QByteArray &format) {
        return availableFormats.contains(format);
    };
    QVERIFY(!ImageUtils::decodeImage(png, QStringLiteral("png"), false).image.isNull());
    QVERIFY(!ImageUtils::decodeImage(jpeg, QStringLiteral("jpeg"), false).image.isNull());
    QVERIFY(!ImageUtils::decodeImage(makeImageBytes("BMP", 20, 10), QStringLiteral("bmp"), false).image.isNull());
    if (hasFormat("webp")) {
        QVERIFY(!ImageUtils::decodeImage(makeImageBytes("WEBP", 20, 10),
                                         QStringLiteral("webp"), false).image.isNull());
    } else {
        const ImageUtils::DecodeResult webp = ImageUtils::decodeImage(
            makeImageBytes("PNG", 4, 4), QStringLiteral("webp"), false);
        QVERIFY(!webp.ok);
        QCOMPARE(webp.errorKey, QStringLiteral("image.error.invalid"));
    }
    if (hasFormat("tiff")) {
        const ImageUtils::DecodeResult tiff = ImageUtils::decodeImage(
            makeImageBytes("TIFF", 20, 10), QStringLiteral("tiff"), false);
        QVERIFY(tiff.ok);
    } else {
        const ImageUtils::DecodeResult tiff = ImageUtils::decodeImage(
            makeImageBytes("PNG", 4, 4), QStringLiteral("tiff"), false);
        QVERIFY(!tiff.ok);
        QCOMPARE(tiff.errorKey, QStringLiteral("image.error.invalid"));
    }
    const ImageUtils::DecodeResult gif = ImageUtils::decodeImage(
        tinyGifBytes(), QStringLiteral("gif"), false);
    if (hasFormat("gif")) {
        QVERIFY(gif.ok);
        QCOMPARE(gif.image.size(), QSize(1, 1));
    } else {
        QVERIFY(!gif.ok);
        QCOMPARE(gif.errorKey, QStringLiteral("image.error.invalid"));
    }
    const ImageUtils::DecodeResult tga = ImageUtils::decodeImage(
        simpleTgaBytes(), QStringLiteral("tga"), false);
    QVERIFY(tga.ok);
    QCOMPARE(tga.image.size(), QSize(2, 2));
    const QByteArray ico = makeImageBytes("ICO", 16, 16);
    if (!ico.isEmpty() && hasFormat("ico"))
        QVERIFY(ImageUtils::decodeImage(ico, QStringLiteral("ico"), false).ok);
    const QByteArray pdf = QByteArray("%PDF-1.4\n1 0 obj\n");
    const ImageUtils::DecodeResult pdfResult = ImageUtils::decodeImage(pdf, QStringLiteral("pdf"), false);
    QVERIFY(!pdfResult.ok);
    QCOMPARE(pdfResult.errorKey, QStringLiteral("image.error.unsupported"));

    const ImageUtils::DecodeResult hugeJpeg = ImageUtils::decodeImage(
        hugeJpegHeader(), QStringLiteral("jpeg"), false);
    QVERIFY(!hugeJpeg.ok);
    QCOMPARE(hugeJpeg.errorKey, QStringLiteral("image.error.too_large_pixels"));

    const QByteArray svg = QByteArray(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"20\">"
        "<rect width=\"40\" height=\"20\" fill=\"red\"/></svg>");
    const ImageUtils::DecodeResult svgResult = ImageUtils::decodeImage(
        svg, QStringLiteral("svg"), false);
    QVERIFY(svgResult.ok);
    QCOMPARE(svgResult.image.size(), QSize(40, 20));

    const QByteArray hugeSvg = QByteArray(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100000\" height=\"100000\">"
        "<rect width=\"1\" height=\"1\"/></svg>");
    const ImageUtils::DecodeResult hugeSvgResult = ImageUtils::decodeImage(
        hugeSvg, QStringLiteral("svg"), false);
    QVERIFY(!hugeSvgResult.ok);
    QCOMPARE(hugeSvgResult.errorKey, QStringLiteral("image.error.too_large_pixels"));

    const QList<QByteArray> badSvgs{
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script></svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" onload=\"bad()\"/>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><foreignObject/></svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"file:///etc/passwd\"/></svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><use href=\"http://evil/x\"/></svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><rect style=\"fill:url(http://evil/x)\"/></svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><animate attributeName=\"x\"/></svg>"),
        QByteArray("<!DOCTYPE svg [<!ENTITY xxe SYSTEM \"file:///etc/passwd\">]>"
                   "<svg xmlns=\"http://www.w3.org/2000/svg\">&xxe;</svg>")
    };
    for (const QByteArray &bad : badSvgs) {
        QByteArray sanitized;
        QVERIFY2(!ImageUtils::sanitizeSvg(bad, &sanitized), bad.constData());
    }

    int w = 0, h = 0;
    bool isSize = false;
    QVERIFY(ImageUtils::parseTitleDisplaySize(QStringLiteral("=300"), &w, &h, &isSize));
    QVERIFY(isSize);
    QCOMPARE(w, 300);
    QCOMPARE(h, 0);
    QVERIFY(ImageUtils::parseTitleDisplaySize(QStringLiteral("=300x200"), &w, &h, &isSize));
    QCOMPARE(w, 300);
    QCOMPARE(h, 200);
    QVERIFY(!ImageUtils::parseTitleDisplaySize(QStringLiteral("=0"), &w, &h, &isSize));
    QVERIFY(!ImageUtils::parseTitleDisplaySize(QStringLiteral("=4000"), &w, &h, &isSize));
    QCOMPARE(ImageUtils::fittedDisplaySize(QSize(4000, 2000), 0, 0), QSize(3200, 1600));
    QCOMPARE(ImageUtils::fittedDisplaySize(QSize(400, 200), 300, 200), QSize(300, 200));
}

void TestMnemora::imageDataUriAndParser()
{
    const QByteArray png = makeImageBytes("PNG", 12, 8);
    const QString uri = ImageUtils::makeDataUri(png, QStringLiteral("image/png"));
    QString mime, format, extension;
    qint64 encodedLength = 0;
    QVERIFY(ImageUtils::parseDataUri(uri, &mime, &format, &extension, &encodedLength));
    QCOMPARE(mime, QStringLiteral("image/png"));
    QCOMPARE(extension, QStringLiteral("png"));
    QVERIFY(encodedLength > 0);
    QByteArray decoded;
    QVERIFY(ImageUtils::decodeDataUri(uri, &decoded));
    QCOMPARE(decoded, png);
    QVERIFY(!ImageUtils::decodeDataUri(QStringLiteral("data:image/png;base64,!!!!"), &decoded));
    QVERIFY(!ImageUtils::decodeDataUri(QStringLiteral("data:text/html;base64,AAAA"), &decoded));
    QVERIFY(!ImageUtils::parseDataUri(QStringLiteral("data:image/svg+xml;base64,")
                                          + QString(ImageUtils::MaxDataUriBase64Bytes + 4, QLatin1Char('A')),
                                      &mime, &format, &extension, &encodedLength));
    const QString badSvgUri = ImageUtils::makeDataUri(
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"><script>x</script></svg>"),
        QStringLiteral("image/svg+xml"));
    QVERIFY(ImageUtils::decodeDataUri(badSvgUri, &decoded));
    QVERIFY(!ImageUtils::decodeImage(decoded, QStringLiteral("svg"), true).ok);

    const QString text = QStringLiteral(
        "![[images/schema.png|300x200]]\n"
        "![[unique.png]]\n"
        "![Alt](../images/schema.png \"=120\")\n"
        "![Data](%1 \"=50\")\n"
        "text ![mid](images/mid.png) after\n").arg(uri);
    TextDocument document;
    QVERIFY(document.loadSynthetic(text));
    MarkdownPreview preview;
    preview.setDocument(&document);
    preview.setActive(true);
    QVERIFY(preview.hasData());

    const auto findImage = [](const QVector<MarkdownRun> &runs, const QString &target) -> const MarkdownRun * {
        for (const MarkdownRun &run : runs) {
            if (run.imageKind != MarkdownImageKind::None && run.imageTarget == target)
                return &run;
        }
        return nullptr;
    };
    const MarkdownRun *wiki = findImage(preview.line(0).runs, QStringLiteral("images/schema.png"));
    QVERIFY(wiki);
    QCOMPARE(wiki->imageKind, MarkdownImageKind::Wiki);
    QCOMPARE(wiki->imageWidth, 300);
    QCOMPARE(wiki->imageHeight, 200);
    const MarkdownRun *unique = findImage(preview.line(1).runs, QStringLiteral("unique.png"));
    QVERIFY(unique);
    const MarkdownRun *md = findImage(preview.line(2).runs, QStringLiteral("../images/schema.png"));
    QVERIFY(md);
    QCOMPARE(md->text, QStringLiteral("Alt"));
    QCOMPARE(md->imageWidth, 120);
    QVERIFY(preview.line(3).runs.size() >= 1);
    const MarkdownRun &dataRun = preview.line(3).runs.first();
    QCOMPARE(dataRun.imageKind, MarkdownImageKind::DataUri);
    QCOMPARE(dataRun.imageMime, QStringLiteral("image/png"));
    QCOMPARE(dataRun.imageWidth, 50);
    QVERIFY(dataRun.imageDataLength > 0);
    QVERIFY(dataRun.imageDataHash != 0);
    QVERIFY(!dataRun.text.contains(QStringLiteral("base64")));
    QVERIFY(dataRun.url.isEmpty());
    const MarkdownRun *mid = findImage(preview.line(4).runs, QStringLiteral("images/mid.png"));
    QVERIFY(mid);
    bool beforeText = false, afterText = false;
    for (const MarkdownRun &run : preview.line(4).runs) {
        if (run.imageKind == MarkdownImageKind::None && run.text.contains(QStringLiteral("text")))
            beforeText = true;
        if (run.imageKind == MarkdownImageKind::None && run.text.contains(QStringLiteral("after")))
            afterText = true;
    }
    QVERIFY(beforeText);
    QVERIFY(afterText);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root));
    const QString base64 = uri.mid(uri.indexOf(QLatin1Char(',')) + 1);
    QVERIFY(writeTextFile(root + QStringLiteral("/note.md"),
                          QByteArray("visibleword\n") + QByteArray("![D](") + uri.toUtf8()
                              + QByteArray(")\n")));
    NoteIndex index;
    index.setVaultRoot(root);
    index.startSearch(base64.left(16), false);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning(), 4000);
    QVERIFY(index.searchResults().isEmpty());
    index.startSearch(QStringLiteral("visibleword"), false);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning() && !index.searchResults().isEmpty(), 4000);
    QCOMPARE(index.searchResults().size(), 1);

    const QByteArray rawBig(ImageUtils::MaxEmbeddedBytes, 'A');
    const QByteArray bigBase64 = rawBig.toBase64();
    const QByteArray bigNote = QByteArray("![big](data:image/png;base64,") + bigBase64
                              + QByteArray(")\nvisibleword\n");
    QVERIFY(bigNote.size() > TextDocument::LargeFileThresholdBytes);
    const QString bigNotePath = dir.filePath(QStringLiteral("big.md"));
    QVERIFY(writeBytes(bigNotePath, bigNote));
    TextDocument bigDoc;
    QVERIFY(bigDoc.openFile(bigNotePath).status == TextDocument::OpenStatus::Ok);
    QVERIFY(bigDoc.isLargeFileMode());
    QVERIFY(bigDoc.effectiveLengthWithoutDataUris() <= TextDocument::LargeFileThresholdBytes);
    Settings settings(dir.filePath(QStringLiteral("big-settings.json")));
    AppController controller(&settings);
    controller.selectFile(bigNotePath);
    QVERIFY(controller.editorOpen());
    QVERIFY(controller.markdownPreviewAvailable());
    controller.selectFolder(dir.path());
    index.startSearch(QStringLiteral("visibleword"), false);
    QTRY_VERIFY_WITH_TIMEOUT(!index.searchRunning(), 4000);
}

void TestMnemora::imageIndexResolutionAndLinks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/images")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/folder")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/notes")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/dup")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/dup2")));
    const QByteArray png = makeImageBytes("PNG", 8, 8);
    QVERIFY(writeBytes(root + QStringLiteral("/images/schema.png"), png));
    QVERIFY(writeBytes(root + QStringLiteral("/unique.png"), png));
    QVERIFY(writeBytes(root + QStringLiteral("/folder/pic.png"), png));
    QVERIFY(writeBytes(root + QStringLiteral("/dup/a.png"), png));
    QVERIFY(writeBytes(root + QStringLiteral("/dup2/a.png"), png));
    QVERIFY(writeBytes(root + QStringLiteral("/notes/note.md"), QByteArray("note\n")));
    QVERIFY(writeBytes(root + QStringLiteral("/code.cpp"), QByteArray("int x;\n")));
    QVERIFY(writeBytes(dir.filePath(QStringLiteral("outside.png")), png));
    QVERIFY(QFile::link(dir.filePath(QStringLiteral("outside.png")),
                        root + QStringLiteral("/link-out.png")));

    NoteIndex index;
    index.setVaultRoot(root);
    QVERIFY(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("images/schema.png"),
                                   QStringLiteral("notes/note.md")).relPath
            == QStringLiteral("images/schema.png"));
    QVERIFY(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("unique.png"),
                                   QStringLiteral("notes/note.md")).relPath
            == QStringLiteral("unique.png"));
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("a.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Ambiguous);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("missing.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::NotFound);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("../outside.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Invalid);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("http://x/a.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Invalid);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Wiki, QStringLiteral("link-out.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::NotFound);

    QVERIFY(index.resolveImageLink(MarkdownImageKind::Markdown, QStringLiteral("../folder/pic.png"),
                                   QStringLiteral("notes/note.md")).relPath
            == QStringLiteral("folder/pic.png"));
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Markdown, QStringLiteral("../../outside.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Invalid);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Markdown, QStringLiteral("/etc/x.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Invalid);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Markdown, QStringLiteral("https://x/a.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::Invalid);
    QCOMPARE(index.resolveImageLink(MarkdownImageKind::Markdown, QStringLiteral("missing.png"),
                                    QStringLiteral("notes/note.md")).status,
             NoteIndex::ImageResolutionStatus::NotFound);

    QCOMPARE(index.quickSwitchFiles(QStringLiteral("code")).size(), 0);
    QVERIFY(!index.quickSwitchFiles(QStringLiteral("note")).isEmpty());
    QCOMPARE(index.imageLinkForRel(QStringLiteral("images/schema.png"),
                                   QStringLiteral("notes/note.md"), 300, 200),
             QStringLiteral("![[images/schema.png|300x200]]"));
    QCOMPARE(index.imageLinkForRel(QStringLiteral("unique.png"), QStringLiteral("notes/note.md")),
             QStringLiteral("![[unique.png]]"));

    QVERIFY(QDir().mkpath(root + QStringLiteral("/.obsidian")));
    const QByteArray appJson = QByteArray("{\"useMarkdownLinks\": true}\n");
    QVERIFY(writeBytes(root + QStringLiteral("/.obsidian/app.json"), appJson));
    index.notifyVaultChanged();
    QVERIFY(index.preferMarkdownLinks());
    QCOMPARE(index.imageLinkForRel(QStringLiteral("images/schema.png"),
                                   QStringLiteral("notes/note.md"), 300, 0),
             QStringLiteral("![schema.png](../images/schema.png \"=300\")"));
    QCOMPARE(index.imageLinkForRel(QStringLiteral("images/schema.png"),
                                   QStringLiteral("notes/note.md"), 0, 0, QStringLiteral("Альт")),
             QStringLiteral("![Альт](../images/schema.png)"));
    QCOMPARE(readBytes(root + QStringLiteral("/.obsidian/app.json")), appJson);
}

void TestMnemora::imageVaultSaveAndSymlinks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    const QString outside = dir.filePath(QStringLiteral("outside"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(outside));
    const QByteArray png = makeImageBytes("PNG", 10, 10);
    VaultController vault;
    QVERIFY(vault.open(root));
    QSignalSpy savedSpy(&vault, &VaultController::imageSaved);

    QCOMPARE(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("../../evil.png"),
                                  png, QStringLiteral("png")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/evil.png")));
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/evil.png")));
    QCOMPARE(readBytes(root + QStringLiteral("/sub/evil.png")), png);
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.last().at(0).toString(), QStringLiteral("sub/evil.png"));

    QCOMPARE(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("evil.png"),
                                  png, QStringLiteral("png")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/evil 1.png")));
    QCOMPARE(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("evil.png"),
                                  png, QStringLiteral("png")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/evil 2.png")));
    QCOMPARE(readBytes(root + QStringLiteral("/sub/evil 1.png")), png);

    QCOMPARE(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("bad|name?.png"),
                                  png, QStringLiteral("png")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/bad_name_.png")));

    const int before = QDir(root + QStringLiteral("/sub")).entryList(QDir::Files).size();
    QVERIFY(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("broken.png"),
                                 QByteArray("not an image"), QStringLiteral("png")) != 0);
    QCOMPARE(QDir(root + QStringLiteral("/sub")).entryList(QDir::Files).size(), before);
    QVERIFY(vault.saveImageBytes(QStringLiteral("sub"), QStringLiteral("huge.jpg"),
                                 hugeJpegHeader(), QStringLiteral("jpeg")) != 0);
    QCOMPARE(QDir(root + QStringLiteral("/sub")).entryList(QDir::Files).size(), before);
    const QStringList leftovers = QDir(root + QStringLiteral("/sub")).entryList(
        QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QString &entry : leftovers)
        QVERIFY2(!entry.startsWith(QStringLiteral(".mnemora-tmp-")), qPrintable(entry));

    const QString source = dir.filePath(QStringLiteral("source.png"));
    QVERIFY(writeBytes(source, png));
    QCOMPARE(vault.saveImageFromAbsolute(source, QStringLiteral("sub")), 0);
    QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/source.png")));
    QCOMPARE(readBytes(root + QStringLiteral("/sub/source.png")), png);

    QVERIFY(QFile::link(source, dir.filePath(QStringLiteral("source-link.png"))));
    QVERIFY(vault.saveImageFromAbsolute(dir.filePath(QStringLiteral("source-link.png")),
                                        QStringLiteral("sub")) != 0);
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        QImage clipboardImage(4, 4, QImage::Format_ARGB32);
        clipboardImage.fill(QColor(Qt::blue));
        clipboard->setImage(clipboardImage);
        QVERIFY(vault.clipboardHasImage());
        QCOMPARE(vault.pasteInto(QStringLiteral("sub")), 0);
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/sub/image.png")));
        const QByteArray pasted = readBytes(root + QStringLiteral("/sub/image.png"));
        QVERIFY(pasted.startsWith("\x89PNG\r\n\x1a\n"));
        clipboard->clear();
    }
    QVERIFY(QFile::link(outside, root + QStringLiteral("/out-alias")));
    QVERIFY(vault.saveImageBytes(QStringLiteral("out-alias"), QStringLiteral("x.png"),
                                 png, QStringLiteral("png")) != 0);
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/x.png")));
    QVERIFY(QFile::link(root + QStringLiteral("/sub/evil.png"),
                        root + QStringLiteral("/image-link.png")));
    vault.refresh();
    QStringList names;
    for (int r = 0; r < vault.tree()->rowCount(); ++r)
        names.append(vault.tree()->index(r).data(VaultTreeModel::NameRole).toString());
    QVERIFY(!names.contains(QStringLiteral("image-link.png")));
    QVERIFY(names.contains(QStringLiteral("sub")));
}

void TestMnemora::imageLinkRewrites()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/notes")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/images")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/media")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/archive/deep")));
    const QByteArray png = makeImageBytes("PNG", 8, 8);
    const QString pic = root + QStringLiteral("/images/pic.png");
    QVERIFY(writeBytes(pic, png));
    QVERIFY(writeBytes(root + QStringLiteral("/Note.md"), QByteArray("# Note\n")));
    const QString note = root + QStringLiteral("/notes/note.md");
    QVERIFY(writeBytes(note, QByteArray(
        "![[images/pic.png|300x200]]\n"
        "![Alt](../images/pic.png \"=120\")\n"
        "![[Note]] [[Note|alias]]\n")));
    NoteIndex index;
    index.setVaultRoot(root);

    const QString movedPic = root + QStringLiteral("/media/pic.png");
    QVERIFY(QFile::rename(pic, movedPic));
    QString error;
    QVERIFY(index.rewriteLinksAfterMove(pic, movedPic, note, false, QString(), nullptr, nullptr));
    QString content = QString::fromUtf8(readBytes(note));
    QVERIFY(content.contains(QStringLiteral("![[media/pic.png|300x200]]")));
    QVERIFY(content.contains(QStringLiteral("![Alt](../media/pic.png \"=120\")")));

    const QString renamedPic = root + QStringLiteral("/media/pic2.png");
    QVERIFY(QFile::rename(movedPic, renamedPic));
    QVERIFY(index.rewriteLinksAfterMove(movedPic, renamedPic, note, false, QString(), nullptr, nullptr));
    content = QString::fromUtf8(readBytes(note));
    QVERIFY(content.contains(QStringLiteral("![[media/pic2.png|300x200]]")));
    QVERIFY(content.contains(QStringLiteral("![Alt](../media/pic2.png \"=120\")")));

    const QString movedNote = root + QStringLiteral("/archive/deep/note.md");
    QVERIFY(QFile::rename(note, movedNote));
    QVERIFY(index.rewriteLinksAfterMove(note, movedNote, movedNote, false, QString(), nullptr, nullptr));
    content = QString::fromUtf8(readBytes(movedNote));
    QVERIFY(content.contains(QStringLiteral("![[media/pic2.png|300x200]]")));
    QVERIFY(content.contains(QStringLiteral("![Alt](../../media/pic2.png \"=120\")")));
    QVERIFY(content.contains(QStringLiteral("![[Note]]")));
}

void TestMnemora::imageCacheAsyncAndLru()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root));
    const QByteArray redPng = makeImageBytes("PNG", 24, 16, QColor(Qt::red));
    const QByteArray greenPng = makeImageBytes("PNG", 24, 16, QColor(Qt::green));
    QVERIFY(writeBytes(root + QStringLiteral("/pic.png"), redPng));
    ImageUtils::ImageCache cache;
    cache.setVaultRoot(root);
    QSignalSpy changedSpy(&cache, &ImageUtils::ImageCache::changed);
    ImageUtils::ImageRequest request;
    request.kind = ImageUtils::ImageRequest::Kind::VaultFile;
    request.relPath = QStringLiteral("pic.png");
    request.key = ImageUtils::ImageRequest::vaultKey(request.relPath);
    ImageUtils::ImageResult result = cache.request(request);
    QCOMPARE(result.state, ImageUtils::ImageResult::State::Loading);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(request.key).state
                                 == ImageUtils::ImageResult::State::Ready,
                             4000);
    result = cache.cachedResult(request.key);
    QVERIFY(!result.image.isNull());
    QCOMPARE(result.naturalSize, QSize(24, 16));
    QVERIFY(changedSpy.count() > 0);

    const QString dataKey = ImageUtils::ImageRequest::dataKey(
        QStringLiteral("/tmp/note.md"), 10, 100, 12345);
    ImageUtils::ImageRequest dataRequest;
    dataRequest.kind = ImageUtils::ImageRequest::Kind::DataUri;
    dataRequest.key = dataKey;
    dataRequest.extension = QStringLiteral("png");
    dataRequest.dataUri = ImageUtils::makeDataUri(greenPng, QStringLiteral("image/png"));
    cache.request(dataRequest);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(dataKey).state
                                 == ImageUtils::ImageResult::State::Ready,
                             4000);
    QVERIFY(cache.cachedResult(dataKey).image.pixelColor(0, 0).green()
            > cache.cachedResult(dataKey).image.pixelColor(0, 0).red());

    cache.invalidatePath(QStringLiteral("pic.png"));
    QVERIFY(!cache.hasKey(request.key));
    QVERIFY(writeBytes(root + QStringLiteral("/pic.png"), greenPng));
    QTest::qWait(150);
    for (int attempt = 0; attempt < 20
                        && cache.cachedResult(request.key).state != ImageUtils::ImageResult::State::Ready;
         ++attempt) {
        if (!cache.hasKey(request.key))
            cache.request(request);
        QTest::qWait(100);
    }
    QCOMPARE(cache.cachedResult(request.key).state, ImageUtils::ImageResult::State::Ready);
    QVERIFY(cache.cachedResult(request.key).image.pixelColor(5, 5).green()
            > cache.cachedResult(request.key).image.pixelColor(5, 5).red());

    cache.invalidateAll();
    QTest::qWait(100);
    cache.request(request);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(request.key).state
                                 == ImageUtils::ImageResult::State::Ready,
                             4000);
    QVERIFY(writeBytes(root + QStringLiteral("/pic.png"), redPng));
    QTRY_VERIFY_WITH_TIMEOUT(!cache.hasKey(request.key), 3000);

    const QString outside = dir.filePath(QStringLiteral("outside.png"));
    QVERIFY(writeBytes(outside, redPng));
    QVERIFY(QFile::link(outside, root + QStringLiteral("/link.png")));
    QTest::qWait(150);
    ImageUtils::ImageRequest linkRequest;
    linkRequest.kind = ImageUtils::ImageRequest::Kind::SingleFile;
    linkRequest.absPath = root + QStringLiteral("/link.png");
    linkRequest.key = ImageUtils::ImageRequest::fileKey(linkRequest.absPath);
    linkRequest.extension = QStringLiteral("png");
    cache.request(linkRequest);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(linkRequest.key).state
                                 == ImageUtils::ImageResult::State::Error,
                             4000);
    QCOMPARE(cache.cachedResult(linkRequest.key).errorKey, QStringLiteral("image.error.security"));

    QVERIFY(ImageUtils::MaxCacheBytes == 64LL * 1024 * 1024);
    const QByteArray big1 = makeImageBytes("PNG", 3000, 3000, QColor(Qt::blue));
    const QByteArray big2 = makeImageBytes("PNG", 3000, 3000, QColor(Qt::yellow));
    QVERIFY(writeBytes(root + QStringLiteral("/big1.png"), big1));
    QVERIFY(writeBytes(root + QStringLiteral("/big2.png"), big2));
    QTest::qWait(200);
    ImageUtils::ImageRequest bigReq1;
    bigReq1.kind = ImageUtils::ImageRequest::Kind::VaultFile;
    bigReq1.relPath = QStringLiteral("big1.png");
    bigReq1.key = ImageUtils::ImageRequest::vaultKey(bigReq1.relPath);
    ImageUtils::ImageRequest bigReq2 = bigReq1;
    bigReq2.relPath = QStringLiteral("big2.png");
    bigReq2.key = ImageUtils::ImageRequest::vaultKey(bigReq2.relPath);
    cache.request(bigReq1);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(bigReq1.key).state
                                 == ImageUtils::ImageResult::State::Ready,
                             8000);
    cache.request(bigReq2);
    QTRY_VERIFY_WITH_TIMEOUT(cache.cachedResult(bigReq2.key).state
                                 == ImageUtils::ImageResult::State::Ready,
                             8000);
    QVERIFY(cache.cacheBytes() <= ImageUtils::MaxCacheBytes);
    QVERIFY(!cache.hasKey(bigReq1.key) || !cache.hasKey(bigReq2.key));

    cache.invalidateAll();
    QVERIFY(cache.cacheBytes() == 0);
    QVERIFY(!cache.hasKey(bigReq1.key));
}

void TestMnemora::imageSingleFileAndMigration()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString work = dir.filePath(QStringLiteral("work"));
    QVERIFY(QDir().mkpath(work + QStringLiteral("/assets")));
    const QByteArray png = makeImageBytes("PNG", 10, 10);
    QVERIFY(writeBytes(work + QStringLiteral("/assets/pic.png"), png));
    const QString outside = dir.filePath(QStringLiteral("outside.png"));
    QVERIFY(writeBytes(outside, png));
    const QString notePath = work + QStringLiteral("/note.md");
    QVERIFY(writeBytes(notePath, QByteArray("# Single\n\n")));
    const QString configFile = dir.filePath(QStringLiteral("settings.json"));
    Settings settings(configFile);
    AppController controller(&settings);
    QSignalSpy insertSpy(&controller, &AppController::insertTextRequested);
    controller.selectFile(notePath);
    QVERIFY(controller.editorOpen());
    QVERIFY(controller.insertImageLinkFromPath(work + QStringLiteral("/assets/pic.png")));
    QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("![pic](assets/pic.png)"));
    QVERIFY(controller.insertImageLinkFromPath(outside));
    QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("![outside](../outside.png)"));
    QVERIFY(!controller.insertImageLinkFromPath(QStringLiteral("https://example.com/a.png")));
    QVERIFY(!controller.insertImageLinkFromPath(work + QStringLiteral("/assets/missing.png")));
    const QString linkPath = work + QStringLiteral("/assets/link.png");
    QVERIFY(QFile::link(outside, linkPath));
    QVERIFY(!controller.insertImageLinkFromPath(linkPath));

    QVERIFY(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("assets/pic.png"), false).ok);
    QVERIFY(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("../outside.png"), false).ok);
    QCOMPARE(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("/etc/x.png"), false).errorKey,
             QStringLiteral("image.error.invalid"));
    QCOMPARE(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("https://x/a.png"), false).errorKey,
             QStringLiteral("image.error.invalid"));
    QCOMPARE(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("assets/link.png"), false).errorKey,
             QStringLiteral("image.error.security"));
    QCOMPARE(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("assets/missing.png"), false).errorKey,
             QStringLiteral("image.error.not_found"));
    QCOMPARE(ImageUtils::resolveSingleImagePath(notePath, QStringLiteral("assets/pic.txt"), false).errorKey,
             QStringLiteral("image.error.unsupported"));

    QSignalSpy pendingSpy(&controller, &AppController::pendingImageSaveRequested);
    controller.handleImageData(QByteArray(ImageUtils::MaxEmbeddedBytes + 1, 'x'),
                               QStringLiteral("big.png"), QStringLiteral("png"));
    QCOMPARE(controller.errorKey(), QStringLiteral("image.error.too_large_single"));
    QCOMPARE(pendingSpy.count(), 0);

    controller.handleImageData(png, QStringLiteral("clip.png"), QStringLiteral("png"));
    QCOMPARE(insertSpy.last().at(0).toString(),
             QStringLiteral("![clip](%1)").arg(ImageUtils::makeDataUri(png, QStringLiteral("image/png"))));
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        QImage clipImage(5, 5, QImage::Format_ARGB32);
        clipImage.fill(QColor(Qt::green));
        clipboard->setImage(clipImage);
        controller.handleClipboardImage();
        QVERIFY(insertSpy.last().at(0).toString().startsWith(
            QStringLiteral("![image](data:image/png;base64,")));
        clipboard->clear();
    }

    const QString vaultRoot = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(vaultRoot + QStringLiteral("/notes")));
    QVERIFY(QDir().mkpath(vaultRoot + QStringLiteral("/images")));
    QVERIFY(writeBytes(vaultRoot + QStringLiteral("/images/schema.png"), png));
    QVERIFY(writeBytes(vaultRoot + QStringLiteral("/notes/note.md"), QByteArray("# Vault\n")));
    controller.selectFolder(vaultRoot);
    QCOMPARE(controller.openVaultFile(QStringLiteral("notes/note.md")), 0);
    QVERIFY(controller.insertImageLinkFromPath(vaultRoot + QStringLiteral("/images/schema.png")));
    QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("![[images/schema.png]]"));
    QVERIFY(QDir().mkpath(vaultRoot + QStringLiteral("/.obsidian")));
    QVERIFY(writeBytes(vaultRoot + QStringLiteral("/.obsidian/app.json"),
                       QByteArray("{\"useMarkdownLinks\": true}\n")));
    controller.notes()->notifyVaultChanged();
    QVERIFY(controller.insertImageLinkFromPath(vaultRoot + QStringLiteral("/images/schema.png")));
    QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("![schema.png](../images/schema.png)"));
}

void TestMnemora::imageEditorPaintResizeAndBroken()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root));
    const QByteArray png = makeImageBytes("PNG", 16, 12, QColor(Qt::red));
    QVERIFY(writeBytes(root + QStringLiteral("/pic.png"), png));
    const QString notePath = root + QStringLiteral("/note.md");
    QVERIFY(writeBytes(notePath, QByteArray("![[pic.png|120]]\n\n")));

    TextDocument document;
    QVERIFY(document.openFile(notePath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    NoteIndex index;
    index.setVaultRoot(root);
    ImageUtils::ImageCache cache;
    cache.setVaultRoot(root);

    EditorItem editor;
    editor.setDocument(&document);
    editor.setNotes(&index);
    editor.setImageCache(&cache);
    editor.setLanguage(LanguageId::Markdown);
    editor.setPreviewEnabled(true);
    editor.setLineNumbersVisible(false);
    editor.setSize(QSizeF(600, 300));
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &down);

    const auto paintEditor = [&editor]() {
        QImage canvas(600, 300, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::white);
        QPainter painter(&canvas);
        editor.paint(&painter);
        painter.end();
        return canvas;
    };

    paintEditor();
    const QString key = ImageUtils::ImageRequest::vaultKey(QStringLiteral("pic.png"));
    QTRY_VERIFY_WITH_TIMEOUT(cache.hasKey(key)
                                 && cache.cachedResult(key).state
                                        == ImageUtils::ImageResult::State::Ready,
                             4000);
    const QImage painted = paintEditor();
    bool foundRed = false;
    int redMaxX = 0;
    int redMaxY = 0;
    for (int y = 0; y < painted.height(); ++y) {
        for (int x = 0; x < painted.width(); ++x) {
            const QColor c = painted.pixelColor(x, y);
            if (c.red() > 180 && c.green() < 90) {
                foundRed = true;
                redMaxX = qMax(redMaxX, x);
                redMaxY = qMax(redMaxY, y);
            }
        }
    }
    QVERIFY(foundRed);

    const QPointF handle(redMaxX - 5.0, redMaxY - 5.0);
    const QPointF target(handle.x() + 30.0, handle.y());
    QMouseEvent press(QEvent::MouseButtonPress, handle, handle, handle, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &press);
    QMouseEvent move(QEvent::MouseMove, target, target, target, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, target, target, target, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &release);
    QVERIFY(document.text().contains(QStringLiteral("![[pic.png|150]]")));

    paintEditor();
    const QPointF imageCenter(redMaxX - 20.0, redMaxY - 20.0);
    QMouseEvent leftPress(QEvent::MouseButtonPress, imageCenter, imageCenter, imageCenter,
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &leftPress);
    QMouseEvent leftRelease(QEvent::MouseButtonRelease, imageCenter, imageCenter, imageCenter,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&editor, &leftRelease);
    QVERIFY(editor.contextImageWidth() >= 120);
    editor.applyContextImageSize(80, 60);
    QVERIFY(document.text().contains(QStringLiteral("![[pic.png|80x60]]")));

    const QString dataNotePath = root + QStringLiteral("/data.md");
    const QByteArray dataUri = ImageUtils::makeDataUri(png, QStringLiteral("image/png")).toUtf8();
    QVERIFY(writeBytes(dataNotePath, QByteArray("![Alt](") + dataUri + QByteArray(")\n\n")));
    TextDocument dataDoc;
    QVERIFY(dataDoc.openFile(dataNotePath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    EditorItem dataEditor;
    dataEditor.setDocument(&dataDoc);
    dataEditor.setNotes(&index);
    dataEditor.setImageCache(&cache);
    dataEditor.setLanguage(LanguageId::Markdown);
    dataEditor.setPreviewEnabled(true);
    dataEditor.setLineNumbersVisible(false);
    dataEditor.setSize(QSizeF(600, 300));
    QKeyEvent dataDown(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&dataEditor, &dataDown);
    int dataRedX = 0, dataRedY = 0;
    for (int attempt = 0; attempt < 30 && dataRedX == 0; ++attempt) {
        QImage canvas(600, 300, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::white);
        QPainter painter(&canvas);
        dataEditor.paint(&painter);
        painter.end();
        for (int y = 0; y < canvas.height() && dataRedX == 0; ++y) {
            for (int x = 0; x < canvas.width(); ++x) {
                const QColor c = canvas.pixelColor(x, y);
                if (c.red() > 180 && c.green() < 90) {
                    dataRedX = x;
                    dataRedY = y;
                    break;
                }
            }
        }
        if (dataRedX == 0)
            QTest::qWait(50);
    }
    QVERIFY(dataRedX > 0);
    QPointF dataPoint(dataRedX + 2.0, dataRedY + 2.0);
    QMouseEvent dataLeft(QEvent::MouseButtonPress, dataPoint, dataPoint, dataPoint,
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&dataEditor, &dataLeft);
    dataEditor.applyContextImageSize(80, 40);
    QVERIFY(dataDoc.text().contains(QStringLiteral("\"=80x40\")")));
    QVERIFY(dataDoc.text().startsWith(QStringLiteral("![Alt](data:image/png;base64,")));

    const QString offscreenPath = root + QStringLiteral("/offscreen.md");
    QVERIFY(writeBytes(root + QStringLiteral("/pic2.png"), png));
    QByteArray offscreenText("![[pic.png]]\n\n");
    for (int i = 0; i < 80; ++i)
        offscreenText += "\n";
    offscreenText += "![[pic2.png]]\n";
    QVERIFY(writeBytes(offscreenPath, offscreenText));
    TextDocument offscreenDoc;
    QVERIFY(offscreenDoc.openFile(offscreenPath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    ImageUtils::ImageCache offscreenCache;
    offscreenCache.setVaultRoot(root);
    EditorItem offscreenEditor;
    offscreenEditor.setDocument(&offscreenDoc);
    offscreenEditor.setNotes(&index);
    offscreenEditor.setImageCache(&offscreenCache);
    offscreenEditor.setLanguage(LanguageId::Markdown);
    offscreenEditor.setPreviewEnabled(true);
    offscreenEditor.setLineNumbersVisible(false);
    offscreenEditor.setSize(QSizeF(600, 200));
    QKeyEvent offscreenDown(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&offscreenEditor, &offscreenDown);
    {
        QImage canvas(600, 200, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::white);
        QPainter painter(&canvas);
        offscreenEditor.paint(&painter);
    }
    QTRY_VERIFY_WITH_TIMEOUT(offscreenCache.hasKey(key), 4000);
    QTest::qWait(150);
    QVERIFY(!offscreenCache.hasKey(
        ImageUtils::ImageRequest::vaultKey(QStringLiteral("pic2.png"))));

    const QString missingPath = root + QStringLiteral("/missing.md");
    QVERIFY(writeBytes(missingPath, QByteArray("![[missing.png]]\n\n")));
    TextDocument missingDoc;
    QVERIFY(missingDoc.openFile(missingPath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    EditorItem missingEditor;
    missingEditor.setDocument(&missingDoc);
    missingEditor.setNotes(&index);
    missingEditor.setImageCache(&cache);
    missingEditor.setLanguage(LanguageId::Markdown);
    missingEditor.setPreviewEnabled(true);
    missingEditor.setLineNumbersVisible(false);
    missingEditor.setSize(QSizeF(600, 300));
    QKeyEvent missingDown(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&missingEditor, &missingDown);
    QSignalSpy findSpy(&missingEditor, &EditorItem::brokenImageFindRequested);
    QImage missingCanvas(600, 300, QImage::Format_ARGB32_Premultiplied);
    missingCanvas.fill(Qt::white);
    {
        QPainter painter(&missingCanvas);
        missingEditor.paint(&painter);
    }
    const QPointF findButton(80.0, 80.0);
    QMouseEvent findPress(QEvent::MouseButtonPress, findButton, findButton, findButton,
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&missingEditor, &findPress);
    QMouseEvent findRelease(QEvent::MouseButtonRelease, findButton, findButton, findButton,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&missingEditor, &findRelease);
    QCOMPARE(findSpy.count(), 1);
}

void TestMnemora::imageDisplayAndInputRegression()
{
    const QByteArray legacyTga = simpleTgaBytes().left(18 + 2 * 2 * 3);
    const ImageUtils::DecodeResult legacyResult =
        ImageUtils::decodeImage(legacyTga, QStringLiteral("tga"), false);
    QVERIFY(legacyResult.ok);
    QCOMPARE(legacyResult.image.size(), QSize(2, 2));
    QCOMPARE(legacyResult.naturalSize, QSize(2, 2));
    QCOMPARE(legacyResult.image.pixelColor(0, 0), QColor(0x80, 0x40, 0x20));
    QVERIFY(ImageUtils::probeImage(legacyTga, QStringLiteral("tga"), false));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("vault"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/images")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/notes")));
    const QByteArray bigRaw(2 * 1024 * 1024, 'A');
    const QString bigUri = QStringLiteral("![Big](data:image/png;base64,")
                           + QString::fromLatin1(bigRaw.toBase64()) + QStringLiteral(")");
    const QString bigPath = root + QStringLiteral("/notes/big.md");
    QVERIFY(writeTextFile(bigPath, (QStringLiteral("# Big\n\n") + bigUri
                                    + QStringLiteral("\n\nvisibleword\n")).toUtf8()));
    TextDocument bigDoc;
    QVERIFY(bigDoc.openFile(bigPath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    EditorItem bigEditor;
    bigEditor.setDocument(&bigDoc);
    bigEditor.setLanguage(LanguageId::Markdown);
    bigEditor.setPreviewEnabled(true);
    bigEditor.setLineNumbersVisible(false);
    bigEditor.setSize(QSizeF(600, 300));
    QKeyEvent downOnce(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&bigEditor, &downOnce);
    QCoreApplication::sendEvent(&bigEditor, &downOnce);
    QElapsedTimer displayTimer;
    displayTimer.start();
    QImage canvas(600, 300, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    bigEditor.paint(&painter);
    painter.end();
    QVERIFY2(displayTimer.elapsed() < 5000, "large data URI display should not stall");
    QVERIFY(bigEditor.contentHeight() < 5000.0);

    const QByteArray png = makeImageBytes("PNG", 16, 12);
    const QString picPath = root + QStringLiteral("/images/pic.png");
    QVERIFY(writeBytes(picPath, png));
    const QString notePath = root + QStringLiteral("/notes/note.md");
    QVERIFY(writeTextFile(notePath, QByteArray("# Note\n\n")));

    TextDocument clipDoc;
    QVERIFY(clipDoc.loadSynthetic(QStringLiteral("# Clip\n\n")));
    EditorItem clipEditor;
    clipEditor.setDocument(&clipDoc);
    clipEditor.setLanguage(LanguageId::Markdown);
    clipEditor.setPreviewEnabled(false);
    clipEditor.setSize(QSizeF(600, 300));
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        QMimeData *mime = new QMimeData;
        QImage clipImage(5, 5, QImage::Format_ARGB32);
        clipImage.fill(Qt::green);
        mime->setImageData(clipImage);
        mime->setText(QStringLiteral("https://example.com/a.png"));
        clipboard->setMimeData(mime);
        QSignalSpy imageSpy(&clipEditor, &EditorItem::clipboardImagePasteRequested);
        QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
        QCoreApplication::sendEvent(&clipEditor, &paste);
        QCOMPARE(imageSpy.count(), 1);
        QCOMPARE(clipDoc.text(), QStringLiteral("# Clip\n\n"));
        clipboard->clear();
    }

    QMimeData fileMime;
    fileMime.setUrls({QUrl::fromLocalFile(picPath)});
    fileMime.setText(picPath);
    QSignalSpy dropSpy(&clipEditor, &EditorItem::imageFilesDropped);
    QDropEvent drop(QPointF(10.0, 10.0), Qt::CopyAction, &fileMime, Qt::LeftButton,
                    Qt::NoModifier);
    QCoreApplication::sendEvent(&clipEditor, &drop);
    QCOMPARE(dropSpy.count(), 1);
    QCOMPARE(dropSpy.last().at(0).toStringList(), QStringList{picPath});

    QMimeData imageMime;
    QImage droppedImage(4, 4, QImage::Format_ARGB32);
    droppedImage.fill(Qt::blue);
    imageMime.setImageData(droppedImage);
    QSignalSpy bytesSpy(&clipEditor, &EditorItem::imageBytesDropped);
    QDropEvent imageDrop(QPointF(10.0, 10.0), Qt::CopyAction, &imageMime, Qt::LeftButton,
                         Qt::NoModifier);
    QCoreApplication::sendEvent(&clipEditor, &imageDrop);
    QCOMPARE(bytesSpy.count(), 1);
    QVERIFY(!bytesSpy.last().at(0).toString().isEmpty());

    Settings settings(dir.filePath(QStringLiteral("settings.json")));
    AppController controller(&settings);
    QSignalSpy insertSpy(&controller, &AppController::insertTextRequested);
    controller.selectFolder(root);
    QCOMPARE(controller.openVaultFile(QStringLiteral("notes/note.md")), 0);
    controller.handleImageFilePaths({picPath});
    QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("![[images/pic.png]]"));
    const QString outsidePath = dir.filePath(QStringLiteral("outside.png"));
    QVERIFY(writeBytes(outsidePath, png));
    controller.handleImageFilePaths({outsidePath});
    QVERIFY(insertSpy.last().at(0).toString().startsWith(
        QStringLiteral("![outside](data:image/png;base64,")));
    const QString symlinkPath = root + QStringLiteral("/images/link.png");
    QVERIFY(QFile::link(picPath, symlinkPath));
    QVERIFY(!controller.insertImageLinkFromPath(symlinkPath));
    QCOMPARE(controller.errorKey(), QStringLiteral("image.error.security"));
    controller.handleImageBase64(QString::fromLatin1(png.toBase64()),
                                 QStringLiteral("drop.png"), QStringLiteral("png"));
    QVERIFY(insertSpy.last().at(0).toString().startsWith(
        QStringLiteral("![drop](data:image/png;base64,")));

    TextDocument htmlDoc;
    QVERIFY(htmlDoc.loadSynthetic(QStringLiteral(
        "<div align=\"center\">![[screenshots/rofi.png]]</div>\n\n"
        "<p align=\"right\">![Alt](screenshots/pic.png \"=120\")</p>\n\n"
        "<div style=\"text-align: left\">![[screenshots/rofi.png|100]]</div>\n\n"
        "<p align=\"center\"><img src=\"screenshots/rofi.png\"></p>\n")));
    MarkdownPreview htmlPreview;
    htmlPreview.setDocument(&htmlDoc);
    htmlPreview.setActive(true);
    auto imageRun = [](const MarkdownLine &line) -> const MarkdownRun * {
        for (const MarkdownRun &run : line.runs) {
            if (run.imageKind != MarkdownImageKind::None)
                return &run;
        }
        return nullptr;
    };
    QCOMPARE(htmlPreview.line(0).align, 1);
    const MarkdownRun *centerWiki = imageRun(htmlPreview.line(0));
    QVERIFY(centerWiki);
    QCOMPARE(centerWiki->imageKind, MarkdownImageKind::Wiki);
    QCOMPARE(centerWiki->imageTarget, QStringLiteral("screenshots/rofi.png"));
    QCOMPARE(htmlPreview.line(2).align, 2);
    const MarkdownRun *rightMd = imageRun(htmlPreview.line(2));
    QVERIFY(rightMd);
    QCOMPARE(rightMd->imageKind, MarkdownImageKind::Markdown);
    QCOMPARE(rightMd->imageTarget, QStringLiteral("screenshots/pic.png"));
    QCOMPARE(rightMd->imageWidth, 120);
    QCOMPARE(htmlPreview.line(4).align, 0);
    const MarkdownRun *leftWiki = imageRun(htmlPreview.line(4));
    QVERIFY(leftWiki);
    QCOMPARE(leftWiki->imageWidth, 100);
    QVERIFY(imageRun(htmlPreview.line(6)) == nullptr);

    TextDocument inlineDoc;
    QVERIFY(inlineDoc.loadSynthetic(QStringLiteral(
        "Text ![[images/pic.png|180]] ![[images/pic.png|60]]\n\n")));
    NoteIndex inlineIndex;
    inlineIndex.setVaultRoot(root);
    ImageUtils::ImageCache inlineCache;
    inlineCache.setVaultRoot(root);
    EditorItem inlineEditor;
    inlineEditor.setDocument(&inlineDoc);
    inlineEditor.setNotes(&inlineIndex);
    inlineEditor.setImageCache(&inlineCache);
    inlineEditor.setLanguage(LanguageId::Markdown);
    inlineEditor.setPreviewEnabled(true);
    inlineEditor.setLineNumbersVisible(false);
    inlineEditor.setFontPixelSize(12);
    inlineEditor.setSize(QSizeF(260, 600));
    QKeyEvent inlineDown(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(&inlineEditor, &inlineDown);
    const QString inlineKey = ImageUtils::ImageRequest::vaultKey(QStringLiteral("images/pic.png"));
    for (int attempt = 0; attempt < 40; ++attempt) {
        QImage inlineCanvas(260, 600, QImage::Format_ARGB32_Premultiplied);
        inlineCanvas.fill(Qt::white);
        QPainter inlinePainter(&inlineCanvas);
        inlineEditor.paint(&inlinePainter);
        inlinePainter.end();
        if (inlineCache.hasKey(inlineKey)
            && inlineCache.cachedResult(inlineKey).state == ImageUtils::ImageResult::State::Ready)
            break;
        QTest::qWait(50);
    }
    QTRY_VERIFY_WITH_TIMEOUT(inlineCache.hasKey(inlineKey), 4000);
    QVERIFY(inlineEditor.contentHeight() < 300.0);
    const auto redPixels = [](const QImage &image) {
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor c = image.pixelColor(x, y);
                if (c.red() > 180 && c.green() < 90)
                    ++count;
            }
        }
        return count;
    };
    const auto paintInline = [&](const QSizeF &size) {
        inlineEditor.setSize(size);
        QImage img(qMax(1, qRound(size.width())), qMax(1, qRound(size.height())),
                   QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        inlineEditor.paint(&p);
        p.end();
        return img;
    };
    QVERIFY(redPixels(paintInline(QSizeF(260, 600))) > 0);
    QVERIFY(redPixels(paintInline(QSizeF(160, 400))) > 0);
    QVERIFY(redPixels(paintInline(QSizeF(420, 500))) > 0);

    ImageViewerItem viewerItem;
    viewerItem.setImageCacheObject(&inlineCache);
    viewerItem.setCacheKey(inlineKey);
    viewerItem.setSize(QSizeF(300, 300));
    const auto paintViewer = [&](const QSizeF &size) {
        viewerItem.setSize(size);
        QImage img(qMax(1, qRound(size.width())), qMax(1, qRound(size.height())),
                   QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        viewerItem.paint(&p);
        p.end();
        return img;
    };
    QVERIFY(redPixels(paintViewer(QSizeF(300, 300))) > 0);
    QVERIFY(redPixels(paintViewer(QSizeF(120, 200))) > 0);
    QVERIFY(redPixels(paintViewer(QSizeF(500, 280))) > 0);

    const QString targetPath = root + QStringLiteral("/notes/target.md");
    QVERIFY(writeTextFile(targetPath, QByteArray("# Target\n")));
    controller.notes()->notifyVaultChanged();
    controller.vault()->toggleDir(QStringLiteral("images"));
    controller.vault()->toggleDir(QStringLiteral("notes"));
    controller.vault()->copyItem(QStringLiteral("images/pic.png"));
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
        const QMimeData *mime = clipboard->mimeData();
        QVERIFY(mime && mime->hasUrls());
        QCOMPARE(mime->urls().first().toLocalFile(), picPath);
    }
    TextDocument pasteDoc;
    QVERIFY(pasteDoc.openFile(notePath, std::nullopt, root).status
            == TextDocument::OpenStatus::Ok);
    EditorItem pasteEditor;
    pasteEditor.setDocument(&pasteDoc);
    pasteEditor.setNotes(controller.notes());
    pasteEditor.setImageCache(controller.images());
    pasteEditor.setLanguage(LanguageId::Markdown);
    pasteEditor.setPreviewEnabled(false);
    pasteEditor.setSize(QSizeF(600, 300));
    QSignalSpy pastedImageSpy(&pasteEditor, &EditorItem::imageFilesPasted);
    QKeyEvent pasteImage(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
    QCoreApplication::sendEvent(&pasteEditor, &pasteImage);
    QCOMPARE(pastedImageSpy.count(), 1);
    QCOMPARE(pastedImageSpy.last().at(0).toStringList(), QStringList{picPath});
    controller.vault()->copyItem(QStringLiteral("notes/target.md"));
    QCoreApplication::sendEvent(&pasteEditor, &pasteImage);
    QVERIFY(pasteDoc.text().contains(QStringLiteral("[[notes/target]]")));

    QCOMPARE(controller.openVaultFile(QStringLiteral("images/pic.png")), 0);
    QVERIFY(controller.imageViewerOpen());
    QCOMPARE(controller.imageViewerTitle(), QStringLiteral("pic.png"));
    QVERIFY(!controller.imageViewerCacheKey().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!controller.imageViewerLoading(), 4000);
    QVERIFY(controller.imageViewerErrorKey().isEmpty());
    controller.closeImageViewer();
    QVERIFY(!controller.imageViewerOpen());
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->clear();
}

QTEST_MAIN(TestMnemora)
#include "test_mnemora.moc"
