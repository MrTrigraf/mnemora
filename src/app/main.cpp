#include "appcontroller.h"
#include "editoritem.h"
#include "searchcontroller.h"
#include "noteindex.h"
#include "settings.h"
#include "textdocument.h"
#include "theme.h"
#include "translator.h"
#include "vaultcontroller.h"

#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <qqml.h>

#ifndef MNEMORA_VERSION
#define MNEMORA_VERSION "dev"
#endif

namespace {

void printUsage(QTextStream &out)
{
    out << "Usage: mnemora [OPTIONS] [FILE|FOLDER]\n\n"
        << "A lightweight local Markdown vault and code editor.\n\n"
        << "Options:\n"
        << "  -h, --help      Show this help and exit\n"
        << "      --version   Show version and exit\n";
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

    Settings settings;
    Translator translator(QLocale::system().name());
    Theme theme;
    AppController controller(&settings);

    if (!initialPath.isEmpty()) {
        const QFileInfo info(initialPath);
        if (info.exists() && info.isDir())
            controller.selectFolder(info.absoluteFilePath());
        else
            controller.selectFile(info.absoluteFilePath());
    }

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

    if (qEnvironmentVariableIsSet("MNEMORA_SMOKE_TEST"))
        QTimer::singleShot(250, &app, &QCoreApplication::quit);

    return app.exec();
}
