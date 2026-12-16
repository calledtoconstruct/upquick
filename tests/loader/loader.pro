TEMPLATE = app
TARGET = loader_test
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = loader_test.cc \
    ../../src/loader/loader.cc \
    ../../src/data/json.cc \
    ../../src/data/theme.cc \
    ../../src/data/actions.cc
