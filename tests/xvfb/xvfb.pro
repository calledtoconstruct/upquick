TEMPLATE = app
TARGET = xvfb_check
CONFIG += console c++17 warn_on
CONFIG -= qt app_bundle
QT -= core gui widgets
INCLUDEPATH += $$PWD/../../src
LIBS += -lxcb -lxcb-randr -lxcb-xtest
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = xvfb_check.cc \
    five_cards.cc \
    ../../src/animate/geom.cc \
    ../../src/bar/strut.cc \
    ../../src/bar/placement.cc \
    ../../src/x11/outputs.cc
