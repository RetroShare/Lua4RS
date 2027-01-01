TEMPLATE = app
TARGET = tst_secrets
QT = core
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua
SOURCES += tst_secrets.cpp ../../Lua/LuaSecrets.cpp
HEADERS += ../../Lua/LuaSecrets.h
