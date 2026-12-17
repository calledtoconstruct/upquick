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
    ../../src/menu/catalog.cc \
    ../../src/menu/background.cc
