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
    data/requests.cc \
    menu/catalog.cc \
    menu/arc.cc \
    menu/background.cc \
    menu/dismiss.cc \
    menu/window.cc \
    menu/host.cc \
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
    data/requests.h \
    menu/catalog.h \
    menu/arc.h \
    menu/background.h \
    menu/dismiss.h \
    menu/window.h \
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
menu.files = $$PWD/../plugins/menu/main.js $$PWD/../plugins/menu/upquick.json
menu.path = /usr/local/share/upquick/plugins/menu
power.files = $$PWD/../plugins/power/main.js $$PWD/../plugins/power/upquick.json
power.path = /usr/local/share/upquick/plugins/power
lock.files = $$PWD/../plugins/lock/main.js $$PWD/../plugins/lock/upquick.json
lock.path = /usr/local/share/upquick/plugins/lock
monitors.files = $$PWD/../plugins/monitors/main.js $$PWD/../plugins/monitors/upquick.json
monitors.path = /usr/local/share/upquick/plugins/monitors
bluetooth.files = $$PWD/../plugins/bluetooth/main.js $$PWD/../plugins/bluetooth/upquick.json
bluetooth.path = /usr/local/share/upquick/plugins/bluetooth
more.files = $$PWD/../plugins/more/main.js $$PWD/../plugins/more/upquick.json
more.path = /usr/local/share/upquick/plugins/more
notifications.files = $$PWD/../plugins/notifications/main.js $$PWD/../plugins/notifications/upquick.json
notifications.path = /usr/local/share/upquick/plugins/notifications
clipboard.files = $$PWD/../plugins/clipboard/main.js $$PWD/../plugins/clipboard/upquick.json
clipboard.path = /usr/local/share/upquick/plugins/clipboard
aiusage.files = $$PWD/../plugins/ai-usage/main.js $$PWD/../plugins/ai-usage/upquick.json
aiusage.path = /usr/local/share/upquick/plugins/ai-usage
barorder.files = $$PWD/../plugins/bar-order/main.js $$PWD/../plugins/bar-order/upquick.json
barorder.path = /usr/local/share/upquick/plugins/bar-order
INSTALLS += target battery calendar volume weather worldclock menu power lock monitors bluetooth more notifications clipboard aiusage barorder
