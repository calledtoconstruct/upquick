# One dock. Widgets and xcb, plus quickjs-ng (libqjs). Not Qt Quick and not QJSEngine.
TEMPLATE = subdirs
CONFIG += ordered
SUBDIRS = src tests/strut tests/xvfb tests/row tests/animate tests/arc tests/loader tests/js tests/pack
