TEMPLATE = app
TARGET = arc_test
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
LIBS += -lm
SOURCES = arc_test.cc \
    ../../src/menu/arc.cc
