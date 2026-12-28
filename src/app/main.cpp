#include "appcontroller.h"
#include "editoritem.h"
#include "imagevieweritem.h"
#include "gitservice.h"
#include "searchcontroller.h"
#include "noteindex.h"
#include "settings.h"
#include "textdocument.h"
#include "theme.h"
#include "translator.h"
#include "vaultcontroller.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLocalSocket>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <qqml.h>

#ifndef MNEMORA_VERSION
#define MNEMORA_VERSION "dev"
#endif

namespace {

class ZoomKeyFilter : public QObject {
public:
    explicit ZoomKeyFilter(Settings *settings, QObject *parent = nullptr)
        : QObject(parent), m_settings(settings)
    {
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        Q_UNUSED(watched);
        if (!m_settings || event->type() != QEvent::KeyPress)
            return false;
        const auto *keyEvent = static_cast<QKeyEvent *>(event);
        const Qt::KeyboardModifiers modifiers = keyEvent->modifiers();
        if (!modifiers.testFlag(Qt::ControlModifier)
            || modifiers.testFlag(Qt::AltModifier)
            || modifiers.testFlag(Qt::MetaModifier)) {
            return false;
        }
        if (keyEvent->key() == Qt::Key_Equal || keyEvent->key() == Qt::Key_Plus) {
            m_settings->zoomIn();
            return true;
        }
        if (keyEvent->key() == Qt::Key_Minus) {
            m_settings->zoomOut();
            return true;
        }
        if (keyEvent->key() == Qt::Key_0) {
            m_settings->resetZoom();
            return true;
        }
        return false;
    }

private:
    Settings *m_settings = nullptr;
};

void printUsage(QTextStream &out)
{
    out << "Usage: mnemora [OPTIONS] [FILE|FOLDER]\n\n"
        << "A lightweight local Markdown vault and code editor.\n\n"
        << "Options:\n"
        << "  -h, --help      Show this help and exit\n"
        << "      --version   Show version and exit\n";
}

int runAskpassHelper(int argc, char **argv)
{
    QCoreApplication helper(argc, argv);
    const QString prompt = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const QString socketName = qEnvironmentVariable("MNEMORA_ASKPASS_SOCKET");
    const QString token = qEnvironmentVariable("MNEMORA_ASKPASS_TOKEN");
    qunsetenv("MNEMORA_ASKPASS_SOCKET");
    qunsetenv("MNEMORA_ASKPASS_TOKEN");
    qunsetenv("MNEMORA_ASKPASS_MODE");
    if (socketName.isEmpty() || token.isEmpty())
        return 1;

    QLocalSocket socket;
    socket.connectToServer(socketName);
    if (!socket.waitForConnected(5000))
        return 1;

    const QByteArray promptBytes = prompt.toUtf8();
    const QByteArray tokenBytes = token.toUtf8();
    QByteArray request;
    request.append(tokenBytes);
    request.append('\n');
    request.append(QByteArray::number(promptBytes.size()));
    request.append('\n');
    request.append(promptBytes);
    socket.write(request);
    socket.flush();
    if (socket.bytesToWrite() > 0 && !socket.waitForBytesWritten(5000))
        return 1;

    QByteArray response;
    int expectedLength = -1;
    int bodyStart = -1;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 600000) {
        if (socket.bytesAvailable() == 0) {
            if (socket.state() != QLocalSocket::ConnectedState)
                break;
            socket.waitForReadyRead(1000);
        }
        response.append(socket.readAll());
        if (response.size() > 1024 * 1024 + 64)
            return 1;
        if (expectedLength < 0) {
            const int newline = response.indexOf('\n');
            if (newline >= 0) {
                bool ok = false;
                const int length = response.left(newline).toInt(&ok);
                if (!ok || length < 0 || length > 1024 * 1024)
                    return 1;
                expectedLength = length;
                bodyStart = newline + 1;
            }
        }
        if (expectedLength >= 0 && response.size() >= bodyStart + expectedLength) {
            const QByteArray answer = response.mid(bodyStart, expectedLength);
            std::fwrite(answer.constData(), 1, static_cast<size_t>(answer.size()), stdout);
            std::fwrite("\n", 1, 1, stdout);
            std::fflush(stdout);
            return 0;
        }
    }
    return 1;
}

int handleHeadlessArguments(int argc, char **argv, QString *initialPath, bool *handled)
{
    *handled = false;
    QTextStream out(stdout);
    QTextStream err(stderr);

    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--version")) {
            out << "mnemora " << MNEMORA_VERSION << Qt::endl;
            *handled = true;
            return 0;
        }
        if (arg == QStringLiteral("--help") || arg == QStringLiteral("-h")) {
            printUsage(out);
            *handled = true;
            return 0;
        }
        if (arg == QStringLiteral("--")) {
            for (++i; i < argc; ++i) {
                const QString positional = QString::fromLocal8Bit(argv[i]);
                if (initialPath->isEmpty()) {
                    *initialPath = positional;
                } else {
                    err << "mnemora: only one path can be opened at a time" << Qt::endl;
                    *handled = true;
                    return 2;
                }
            }
            break;
        }
        if (arg.startsWith(QLatin1Char('-'))) {
            err << "mnemora: unknown option: " << arg << Qt::endl;
            printUsage(err);
            *handled = true;
            return 2;
        }
        if (!initialPath->isEmpty()) {
            err << "mnemora: only one path can be opened at a time" << Qt::endl;
            *handled = true;
            return 2;
        }
        *initialPath = arg;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsSet("MNEMORA_ASKPASS_MODE"))
        return runAskpassHelper(argc, argv);

    QString initialPath;
    bool handled = false;
    const int earlyExit = handleHeadlessArguments(argc, argv, &initialPath, &handled);
    if (handled)
        return earlyExit;

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("mnemora"));
    QGuiApplication::setOrganizationName(QStringLiteral("Mnemora"));
    QGuiApplication::setApplicationVersion(QStringLiteral(MNEMORA_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("mnemora"));

    QFont monospaceFont(QStringLiteral("monospace"));
    monospaceFont.setStyleHint(QFont::Monospace);
    QGuiApplication::setFont(monospaceFont);
    QQuickStyle::setStyle(QStringLiteral("Material"));

    qmlRegisterType<EditorItem>("Mnemora", 1, 0, "Editor");
    qmlRegisterType<ImageViewerItem>("Mnemora", 1, 0, "ImageViewer");
    qmlRegisterUncreatableType<TextDocument>("Mnemora", 1, 0, "TextDocument",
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
    qmlRegisterUncreatableType<FileBrowser>(
        "Mnemora", 1, 0, "FileBrowser",
        QStringLiteral("FileBrowser is owned by AppController"));

    Settings settings;
    Translator translator(QLocale::system().name());
    Theme theme;
    theme.setTextScale(settings.textScale());
    QObject::connect(&settings, &Settings::textScaleChanged, &theme,
                     [&theme, &settings] { theme.setTextScale(settings.textScale()); });
    ZoomKeyFilter zoomFilter(&settings);
    app.installEventFilter(&zoomFilter);
    AppController controller(&settings);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("controller"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("appVersion"), QStringLiteral("v") + QStringLiteral(MNEMORA_VERSION));
    engine.rootContext()->setContextProperty(QStringLiteral("homePath"), QDir::homePath());

    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!initialPath.isEmpty()) {
        QTimer::singleShot(0, &app, [&controller, initialPath]() {
            const QFileInfo info(initialPath);
            if (info.exists() && info.isDir())
                controller.selectFolder(info.absoluteFilePath());
            else
                controller.selectFile(info.absoluteFilePath());
        });
    }

    if (qEnvironmentVariableIsSet("MNEMORA_SMOKE_TEST"))
        QTimer::singleShot(250, &app, &QCoreApplication::quit);

    return app.exec();
}
