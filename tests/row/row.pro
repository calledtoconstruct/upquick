TEMPLATE = app
TARGET = row_test
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = row_test.cc \
    ../../src/data/json.cc \
    ../../src/data/time.cc \
    ../../src/data/battery.cc \
    ../../src/data/cpu.cc \
    ../../src/data/memory.cc \
    ../../src/data/disk.cc \
    ../../src/data/network.cc \
    ../../src/data/volume.cc \
    ../../src/data/i3.cc \
    ../../src/data/theme.cc \
    ../../src/data/actions.cc \
    ../../src/bar/layout.cc \
    ../../src/menu/dismiss.cc
