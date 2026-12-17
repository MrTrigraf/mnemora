TEMPLATE = lib
TARGET = mnemora_core
CONFIG += staticlib

include($$PWD/../../common.pri)

QT += core gui qml quick

DESTDIR = $$OUT_PWD/../../lib
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD $$PWD/../text $$PWD/../editor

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
    ../editor/editoritem.h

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
    ../editor/editoritem.cpp
