TEMPLATE = app
TARGET = tst_http
QT = core network
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua
SOURCES += tst_http.cpp ../../Lua/LuaHttpOptions.cpp ../../Lua/LuaSecrets.cpp ../../Lua/LuaJsonApi.cpp
HEADERS += ../../Lua/LuaHttpOptions.h ../../Lua/LuaSecrets.h ../../Lua/LuaJsonApi.h ../../Lua/LuaExecutionGuard.h
include(../../lua.pri)
!win32: LIBS += -pthread
