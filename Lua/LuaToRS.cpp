#include "LuaToRS.h"
#include "interface/L4RInterface.h"
#include "helper.h"

#include <retroshare/rsinit.h>

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

// helper
int getArgCount(lua_State* L)
{
    return lua_gettop(L);
}

// no extern "C" for these function since you can overload them like this in C
// table
void pushTable(lua_State* L, int tableTop, const std::string& name, int value)
{
    if(name == "")
        return;

    lua_pushstring(L, name.c_str());
    lua_pushinteger(L, value);
    lua_settable(L, tableTop);
}

void pushTable(lua_State* L, int tableTop, const std::string& name, uint value)
{
    if(name == "")
        return;

    lua_pushstring(L, name.c_str());
    lua_pushinteger(L, value);
    lua_settable(L, tableTop);
}

void pushTable(lua_State* L, int tableTop, const std::string& name, const std::string& value)
{
    if(name == "" || value == "")
        return;

    lua_pushstring(L, name.c_str());
    lua_pushstring(L, value.c_str());
    lua_settable(L, tableTop);
}

void pushTable(lua_State* L, int tableTop, const std::string& name, int (*f)(lua_State*))
{
    if(name == "" || f == nullptr)
        return;

    lua_pushstring(L, name.c_str());
    lua_pushcfunction(L, f);
    lua_settable(L, tableTop);
}

// array
void pushArray(lua_State* L, int tableTop, int index, int value)
{
    if(index < 1)
        return;

    lua_pushinteger(L, index);
    lua_pushinteger(L, value);
    lua_settable(L, tableTop);
}

void pushArray(lua_State* L, int tableTop, int index, uint value)
{
    if(index < 1)
        return;

    lua_pushinteger(L, index);
    lua_pushinteger(L, value);
    lua_settable(L, tableTop);
}

void pushArray(lua_State* L, int tableTop, int index, const std::string& value)
{
    if(index < 1 || value == "")
        return;

    lua_pushinteger(L, index);
    lua_pushstring(L, value.c_str());
    lua_settable(L, tableTop);
}

extern "C" {
    // functions

    int rs_print(lua_State* L)
    {
        // Any values, like print. Collected in a Lua buffer: luaL_tolstring can
        // raise an error (a failing __tostring), which would skip C++ destructors.
        const int argc = lua_gettop(L);
        luaL_Buffer b;
        luaL_buffinit(L, &b);
        for(int n = 1; n <= argc; ++n)
        {
            luaL_tolstring(L, n, nullptr);
            luaL_addvalue(&b);
            if(n < argc) luaL_addchar(&b, '\t');
        }
        luaL_pushresult(&b);
        size_t length = 0;
        const char* text = lua_tolstring(L, -1, &length);
        emit L4R::L4RConfig->getCore()->emitAppendOutput(QString::fromUtf8(text, int(length)));
        return 0;
    }

    int rs_clear(lua_State* /*L*/)
    {
        emit L4R::L4RConfig->getCore()->emitClearOutput();
        return 0;
    }

    int rs_luaFolder(lua_State *L)
    {
        lua_pushstring(L, L4R::L4RConfig->getCore()->getPath().c_str());
        return 1;
    }

    // rs.version() -> {gui, lib}, both of the running RetroShare
    int rs_version(lua_State* L)
    {
        lua_createtable(L, 0, 2);
        lua_pushstring(L, guiVersion().c_str());
        lua_setfield(L, -2, "gui");
        lua_pushstring(L, RsInit::libRetroShareVersion());
        lua_setfield(L, -2, "lib");
        return 1;
    }
}
