TEMPLATE = app
TARGET = brochurecascades
CONFIG += qt warn_on release cascades
QT += declarative
LIBS += -lbbcascades -lbbdata -lbbsystem -lbb -lbbutility
INCLUDEPATH += src
SOURCES += src/main.cpp
OTHER_FILES += assets/main.qml assets/MiniActionBar.qml
