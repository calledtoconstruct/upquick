QT += widgets
CONFIG += c++17 warn_on
CONFIG -= app_bundle
TARGET = upquick
TEMPLATE = app
INCLUDEPATH += $$PWD
LIBS += -lxcb -lxcb-randr
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = \
    main.cc \
    lock.cc \
    bar/strut.cc \
    bar/placement.cc \
    bar/pin_query.cc \
    bar/bar.cc \
    bar/controller.cc \
    x11/atoms.cc \
    x11/outputs.cc
HEADERS = \
    lock.h \
    bar/strut.h \
    bar/placement.h \
    bar/pin_query.h \
    bar/bar.h \
    bar/controller.h \
    x11/atoms.h \
    x11/outputs.h
