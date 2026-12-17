#include "appcontroller.h"
#include "editoritem.h"
#include "encoding.h"
#include "fileio.h"
#include "piecetable.h"
#include "settings.h"
#include "textdocument.h"
#include "theme.h"
#include "translator.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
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

} // namespace

class TestMnemora : public QObject {
    Q_OBJECT

private slots:
    void defaultThemeLoads();
    void externalThemeOverridesAndDerives();
    void invalidThemeFallsBack();
    void brokenSymlinkFallsBack();
    void themeReloadsOnFileChange();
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

    QVERIFY(writeTextFile(themePath, externalThemeJson(QStringLiteral("#00FF00"), QStringLiteral("renamed"))));
    QTRY_VERIFY_WITH_TIMEOUT(spy.count() > 0, 4000);
    QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QColor(QStringLiteral("#00FF00")), 4000);
    QCOMPARE(theme.name(), QStringLiteral("renamed"));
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

QTEST_MAIN(TestMnemora)
#include "test_mnemora.moc"
