# One dock. Widgets and xcb only: no Quick, no WebEngine, no QuickJS.
TEMPLATE = subdirs
CONFIG += ordered
SUBDIRS = src tests/strut tests/xvfb tests/row tests/animate
