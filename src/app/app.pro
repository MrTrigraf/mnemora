TEMPLATE = app
TARGET = mnemora

include($$PWD/../../common.pri)

CONFIG += qtquickcompiler

QT += core gui qml quick quickcontrols2 network svg

DEFINES += MNEMORA_VERSION=\\\"$$MNEMORA_VERSION\\\"

DESTDIR = $$OUT_PWD/../..
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD/../core $$PWD/../text $$PWD/../editor $$PWD/../syntax $$PWD/../vault $$PWD/../markdown $$PWD/../notes $$PWD/../git $$PWD/../images
LIBS += -L$$OUT_PWD/../../lib -lmnemora_core
PRE_TARGETDEPS += $$OUT_PWD/../../lib/libmnemora_core.a

SOURCES += main.cpp
RESOURCES += $$PWD/../../resources/resources.qrc

unix:!macx:QMAKE_LFLAGS += -Wl,--as-needed

target.path = $$PREFIX/bin

desktop.path = $$PREFIX/share/applications
desktop.files = $$PWD/../../share/mnemora.desktop

icon.path = $$PREFIX/share/icons/hicolor/scalable/apps
icon.files = $$PWD/../../share/mnemora.svg

license.path = $$PREFIX/share/licenses/mnemora
license.files = $$PWD/../../LICENSE

readme.path = $$PREFIX/share/doc/mnemora
readme.files = $$PWD/../../README.md $$PWD/../../README.en.md

screenshots.path = $$PREFIX/share/doc/mnemora/docs/screenshots
screenshots.files = $$PWD/../../docs/screenshots/live-preview.png $$PWD/../../docs/screenshots/main-menu.png $$PWD/../../docs/screenshots/quick-open.png

notices.path = $$PREFIX/share/doc/mnemora
notices.files = $$PWD/../../THIRD_PARTY_NOTICES.md

INSTALLS += target desktop icon license readme screenshots notices
