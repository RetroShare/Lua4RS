TEMPLATE = app
TARGET = tst_canvas
QT = core gui widgets
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua ../../gui ../..
SOURCES += tst_canvas.cpp ../../Lua/LuaCanvas.cpp ../../Lua/LuaSandbox.cpp ../../gui/CanvasWidget.cpp
HEADERS += ../../Lua/LuaCanvas.h ../../Lua/LuaSandbox.h ../../Lua/LuaExecutionGuard.h ../../gui/CanvasWidget.h
include(../../lua.pri)
!win32: LIBS += -pthread
