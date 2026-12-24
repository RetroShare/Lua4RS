TEMPLATE = app
TARGET = tst_automation
QT = core gui widgets
CONFIG += console c++17
CONFIG -= app_bundle
INCLUDEPATH += ../../Lua ../../gui ../..
SOURCES += tst_automation.cpp ../../gui/AutomationTab.cpp ../../gui/Lua4RSTextEdit.cpp ../../Lua/LuaContainer.cpp
HEADERS += ../../gui/AutomationTab.h ../../gui/Lua4RSTextEdit.h ../../Lua/LuaTriggerTags.h
FORMS += ../../gui/AutomationTab.ui
# RetroShare logging (util/rsdebug.h, header-only)
INCLUDEPATH += $$PWD/../../../../libretroshare/src
QMAKE_CXXFLAGS += -isystem $$PWD/../../../../supportlibs/rapidjson/include
