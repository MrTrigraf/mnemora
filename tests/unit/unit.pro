TEMPLATE = app
TARGET = mnemora_tests
CONFIG += console

include($$PWD/../../common.pri)

QT += core gui qml quick quickcontrols2 testlib network svg

DESTDIR = $$OUT_PWD/../..
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD/../../src/core $$PWD/../../src/text $$PWD/../../src/editor $$PWD/../../src/syntax $$PWD/../../src/vault $$PWD/../../src/markdown $$PWD/../../src/notes $$PWD/../../src/git $$PWD/../../src/images
LIBS += -L$$OUT_PWD/../../lib -lmnemora_core
PRE_TARGETDEPS += $$OUT_PWD/../../lib/libmnemora_core.a

SOURCES += ../test_mnemora.cpp
RESOURCES += $$PWD/../../resources/resources.qrc
