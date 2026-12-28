TEMPLATE = lib
TARGET = mnemora_core
CONFIG += staticlib
QMAKE_CFLAGS += -std=c99

include($$PWD/../../common.pri)

QT += core gui qml quick network svg

DESTDIR = $$OUT_PWD/../../lib
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD $$PWD/../text $$PWD/../editor $$PWD/../syntax $$PWD/../vault $$PWD/../markdown $$PWD/../markdown/cmark-gfm $$PWD/../notes $$PWD/../git $$PWD/../images

HEADERS += \
    appcontroller.h \
    filebrowser.h \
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
    ../vault/vaultutils.h \
    ../markdown/markdownpreview.h \
    ../markdown/markdowntable.h \
    ../notes/noteindex.h \
    ../images/imageutils.h \
    ../images/imagecache.h \
    ../images/imagevieweritem.h \
    ../git/gitservice.h

SOURCES += \
    appcontroller.cpp \
    filebrowser.cpp \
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
    ../markdown/markdownpreview.cpp \
    ../markdown/markdowntable.cpp \
    ../notes/noteindex.cpp \
    ../images/imageutils.cpp \
    ../images/imagecache.cpp \
    ../images/imagevieweritem.cpp \
    ../git/gitservice.cpp \
    ../markdown/cmark-gfm/arena.c \
    ../markdown/cmark-gfm/autolink.c \
    ../markdown/cmark-gfm/blocks.c \
    ../markdown/cmark-gfm/buffer.c \
    ../markdown/cmark-gfm/cmark.c \
    ../markdown/cmark-gfm/cmark_ctype.c \
    ../markdown/cmark-gfm/commonmark.c \
    ../markdown/cmark-gfm/core-extensions.c \
    ../markdown/cmark-gfm/ext_scanners.c \
    ../markdown/cmark-gfm/footnotes.c \
    ../markdown/cmark-gfm/houdini_href_e.c \
    ../markdown/cmark-gfm/houdini_html_e.c \
    ../markdown/cmark-gfm/houdini_html_u.c \
    ../markdown/cmark-gfm/html.c \
    ../markdown/cmark-gfm/inlines.c \
    ../markdown/cmark-gfm/iterator.c \
    ../markdown/cmark-gfm/latex.c \
    ../markdown/cmark-gfm/linked_list.c \
    ../markdown/cmark-gfm/man.c \
    ../markdown/cmark-gfm/map.c \
    ../markdown/cmark-gfm/node.c \
    ../markdown/cmark-gfm/plaintext.c \
    ../markdown/cmark-gfm/plugin.c \
    ../markdown/cmark-gfm/references.c \
    ../markdown/cmark-gfm/registry.c \
    ../markdown/cmark-gfm/render.c \
    ../markdown/cmark-gfm/scanners.c \
    ../markdown/cmark-gfm/strikethrough.c \
    ../markdown/cmark-gfm/syntax_extension.c \
    ../markdown/cmark-gfm/table.c \
    ../markdown/cmark-gfm/tagfilter.c \
    ../markdown/cmark-gfm/tasklist.c \
    ../markdown/cmark-gfm/utf8.c \
    ../markdown/cmark-gfm/xml.c \
    ../vault/vaultutils.cpp
