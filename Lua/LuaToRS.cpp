#include "LuaToRS.h"
#include "interface/L4RInterface.h"
#include "helper.h"

#include <retroshare/rsinit.h>
#include <retroshare/rsplugin.h>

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

    // rs.notify(title, text?) -> true | false, why
    int rs_notify(lua_State* L)
    {
        size_t titleLength = 0, textLength = 0;
        const char* title = luaL_checklstring(L, 1, &titleLength);
        const char* text = luaL_optlstring(L, 2, "", &textLength);
        if(titleLength + textLength > 64 * 1024) return luaL_error(L, "notification text too long");
        bool shown = false;
        const char* why = "";
        // QStrings end before anything can raise a Lua error (longjmp).
        shown = L4R::L4RConfig->getCore()->notifyFromScript(QString::fromUtf8(title, int(titleLength)),
                                                            QString::fromUtf8(text, int(textLength)), why);
        lua_pushboolean(L, shown);
        if(shown) return 1;
        lua_pushstring(L, why);
        return 2;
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

    // rs.plugins() -> array of {name, version, revision} of the loaded plugins
    int rs_plugins(lua_State* L)
    {
        lua_newtable(L);
        int n = 0;
        for(int i = 0; i < rsPlugins->nbPlugins(); ++i)
        {
            const RsPlugin* plugin = rsPlugins->plugin(i);
            if(!plugin) continue; // disabled or failed to load
            int major = 0, minor = 0, build = 0, revision = 0;
            plugin->getPluginVersion(major, minor, build, revision);
            lua_createtable(L, 0, 3);
            lua_pushstring(L, plugin->getPluginName().c_str());
            lua_setfield(L, -2, "name");
            lua_pushfstring(L, "%d.%d.%d", major, minor, build);
            lua_setfield(L, -2, "version");
            lua_pushinteger(L, revision);
            lua_setfield(L, -2, "revision");
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
}

// TODO: other services, not bound yet:
//   GXS forums/channels/boards (rsgxsforums.h, rsgxschannels.h, rsposted.h):
//     read: get*Summaries, getForumContent, getChannelContent; write: createPost,
//     subscribeTo*. Content is other people's text (untrusted). These calls block
//     in C, where the time limit does not interrupt them.
//   rsBroadcastDiscovery->getDiscoveredPeers (read; nodes in the local network)
//   rsTurtle->getTrafficStatistics, rsDht->getDhtPeers, rsGRouter->getRoutingMatrixInfo
//     (read; statistics for tinkerers)
