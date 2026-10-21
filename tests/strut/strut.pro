TEMPLATE = app
TARGET = strut_test
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = strut_test.cc \
    ../../src/bar/strut.cc \
    ../../src/bar/placement.cc \
    ../../src/bar/pin_query.cc \
    ../../src/lock.cc
