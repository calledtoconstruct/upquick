# Copies the five first-party cards. The binary is installed from src/src.pro.
TEMPLATE = aux
CONFIG -= qt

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
INSTALLS += battery calendar volume weather worldclock
