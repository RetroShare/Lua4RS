TEMPLATE = app
TARGET = tst_later
QT = core
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua
SOURCES += tst_later.cpp ../../Lua/LuaLater.cpp
HEADERS += ../../Lua/LuaLater.h
include(../../lua.pri)
!win32: LIBS += -pthread
