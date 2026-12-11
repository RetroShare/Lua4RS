TEMPLATE = app
TARGET = tst_http
QT = core
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua
SOURCES += tst_http.cpp ../../Lua/LuaHttpOptions.cpp
HEADERS += ../../Lua/LuaHttpOptions.h
include(../../lua.pri)
