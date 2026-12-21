TEMPLATE = app
TARGET = js_test
CONFIG += console c++17 warn_on
QT += widgets
CONFIG -= app_bundle
INCLUDEPATH += $$PWD/../../src
LIBS += -lqjs
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = js_test.cc \
    ../../src/js/runtime.cc \
    ../../src/data/actions.cc \
    ../../src/data/requests.cc \
    ../../src/data/json.cc \
    ../../src/data/cpu.cc \
    ../../src/data/memory.cc \
    ../../src/data/disk.cc \
    ../../src/data/network.cc \
    ../../src/data/volume.cc \
    ../../src/data/battery.cc \
    ../../src/data/time.cc \
    ../../src/data/theme.cc \
    ../../src/data/i3.cc \
    ../../src/bar/layout.cc \
    ../../src/menu/catalog.cc \
    ../../src/menu/background.cc
