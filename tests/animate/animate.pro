TEMPLATE = app
TARGET = animate_test
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
QMAKE_CXXFLAGS += -Wall -Wextra
LIBS += -lm
SOURCES = animate_test.cc \
    ../../src/animate/geom.cc \
    ../../src/animate/motion.cc
