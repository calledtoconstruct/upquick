QT += widgets network
CONFIG += c++17 warn_on
CONFIG -= app_bundle
TARGET = upquick
TEMPLATE = app
INCLUDEPATH += $$PWD
LIBS += -lxcb -lxcb-randr -lpulse -lqjs
QMAKE_CXXFLAGS += -Wall -Wextra
SOURCES = \
    main.cc \
    lock.cc \
    bar/strut.cc \
    bar/placement.cc \
    bar/pin_query.cc \
    bar/layout.cc \
    bar/bar.cc \
    bar/controller.cc \
    data/json.cc \
    data/time.cc \
    data/battery.cc \
    data/cpu.cc \
    data/memory.cc \
    data/disk.cc \
    data/network.cc \
    data/volume.cc \
    data/pulse.cc \
    data/i3.cc \
    data/theme.cc \
    data/weather.cc \
    data/zones.cc \
    data/weather_client.cc \
    data/actions.cc \
    x11/atoms.cc \
    x11/outputs.cc \
    animate/geom.cc \
    animate/motion.cc \
    surface/surface.cc \
    loader/loader.cc \
    loader/png.cc \
    js/runtime.cc
HEADERS = \
    lock.h \
    bar/strut.h \
    bar/placement.h \
    bar/pin_query.h \
    bar/icons.h \
    bar/layout.h \
    bar/bar.h \
    bar/controller.h \
    data/json.h \
    data/time.h \
    data/battery.h \
    data/cpu.h \
    data/memory.h \
    data/disk.h \
    data/network.h \
    data/volume.h \
    data/pulse.h \
    data/i3.h \
    data/theme.h \
    data/weather.h \
    data/zones.h \
    data/weather_client.h \
    data/actions.h \
    x11/atoms.h \
    x11/outputs.h \
    animate/ease.h \
    animate/geom.h \
    animate/motion.h \
    surface/surface.h \
    loader/loader.h \
    loader/png.h \
    js/runtime.h

target.path = /usr/local/bin
battery.files = $$PWD/../plugins/battery/main.js $$PWD/../plugins/battery/upquick.json
battery.path = /usr/local/share/upquick/plugins/battery
calendar.files = $$PWD/../plugins/calendar/main.js $$PWD/../plugins/calendar/upquick.json
calendar.path = /usr/local/share/upquick/plugins/calendar
volume.files = $$PWD/../plugins/volume/main.js $$PWD/../plugins/volume/upquick.json
volume.path = /usr/local/share/upquick/plugins/volume
weather.files = $$PWD/../plugins/weather/main.js $$PWD/../plugins/weather/upquick.json
weather.path = /usr/local/share/upquick/plugins/weather
worldclock.files = $$PWD/../plugins/world-clock/main.js $$PWD/../plugins/world-clock/upquick.json
worldclock.path = /usr/local/share/upquick/plugins/world-clock
INSTALLS += target battery calendar volume weather worldclock
