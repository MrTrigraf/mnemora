TEMPLATE = app
TARGET = mnemora_bench
CONFIG += console

include($$PWD/../../common.pri)

QT += core gui qml quick network svg

DESTDIR = $$OUT_PWD/../..
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc

INCLUDEPATH += $$PWD/../../src/core $$PWD/../../src/text $$PWD/../../src/editor $$PWD/../../src/syntax $$PWD/../../src/markdown $$PWD/../../src/notes $$PWD/../../src/images
LIBS += -L$$OUT_PWD/../../lib -lmnemora_core
PRE_TARGETDEPS += $$OUT_PWD/../../lib/libmnemora_core.a

SOURCES += ../bench_editor.cpp
