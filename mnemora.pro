TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = core app tests

core.file = src/core/core.pro
app.file = src/app/app.pro
tests.file = tests/tests.pro

app.depends = core
tests.depends = core
