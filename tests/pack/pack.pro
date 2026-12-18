TEMPLATE = app
TARGET = pack_test
CONFIG += console c++17 warn_on
CONFIG -= app_bundle
QT += core
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = pack_test.cc \
    ../../src/data/json.cc \
    ../../src/data/theme.cc \
    ../../src/data/weather.cc \
    ../../src/data/zones.cc \
    ../../src/data/actions.cc \
    ../../src/loader/loader.cc
