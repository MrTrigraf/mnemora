TEMPLATE = lib
TARGET = mnemora_core
CONFIG += staticlib

include($$PWD/../../common.pri)

QT += core gui qml quick

DESTDIR = $$OUT_PWD/../../lib
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD $$PWD/../text $$PWD/../editor $$PWD/../syntax $$PWD/../vault

HEADERS += \
    appcontroller.h \
    paths.h \
    pathwatch.h \
    settings.h \
    theme.h \
    translator.h \
    ../text/encoding.h \
    ../text/fileio.h \
    ../text/piecetable.h \
    ../text/textdocument.h \
    ../editor/editoritem.h \
    ../editor/literalsearch.h \
    ../editor/searchcontroller.h \
    ../syntax/highlighter.h \
    ../syntax/language.h \
    ../syntax/lexer.h \
    ../vault/vaultcontroller.h \
    ../vault/vaulttreemodel.h \
    ../vault/vaultutils.h

SOURCES += \
    appcontroller.cpp \
    paths.cpp \
    settings.cpp \
    theme.cpp \
    translator.cpp \
    ../text/encoding.cpp \
    ../text/fileio.cpp \
    ../text/piecetable.cpp \
    ../text/textdocument.cpp \
    ../editor/editoritem.cpp \
    ../editor/literalsearch.cpp \
    ../editor/searchcontroller.cpp \
    ../syntax/highlighter.cpp \
    ../syntax/language.cpp \
    ../syntax/lexer.cpp \
    ../syntax/lexers_clike.cpp \
    ../syntax/lexers_data.cpp \
    ../syntax/lexers_markup.cpp \
    ../syntax/lexers_script.cpp \
    ../syntax/lexers_sql.cpp \
    ../vault/vaultcontroller.cpp \
    ../vault/vaulttreemodel.cpp \
    ../vault/vaultutils.cpp
