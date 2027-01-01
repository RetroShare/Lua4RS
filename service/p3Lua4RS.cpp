#include <sstream>
#include <algorithm>

#include <rsitems/rsconfigitems.h>
#include <util/rstime.h>

#include "p3Lua4RS.h"
#include "Lua/LuaCore.h"
#ifdef LUA4RS_MCP
#include "mcp/Lua4RSTools.h"
#include "mcp/McpServer.h"
#endif

#include "util/rsdebug.h"

#define L4RCONFIG_TIMER_STARTUP "L4RCONFIG_TIMER_STARTUP"
// Old setting (tick interval), no longer used: timers are checked every
// second, a longer interval only made them late and could skip "once".
#define L4RCONFIG_TIMER_TICK    "L4RCONFIG_TIMER_TICK"

/* DEFINE INTERFACE POINTER! */
L4RInterface* L4R::L4RConfig = NULL;

p3Lua4RS::p3Lua4RS() :
    RsTickingThread(), p3Config(),
    _lastRun( time(0) ),
    _initTime( time(0) ),
    _startUpEventTriggered( false ),
    _luaCore(new LuaCore())
{
    _secondsToStarUpEvent = 15; // RetroShare needs a while to load identities, lobbies, ...

    // Script approvals live in this (signed + encrypted) config. By default it
    // is only saved when RetroShare closes: after a crash, a withdrawn approval
    // or a replaced token would be valid again.
    const auto saveNow = [this]() { IndicateConfigChanged(RsConfigMgr::CheckPriority::SAVE_NOW); };
    _luaCore->trustStore().setChangedCallback(saveNow);
    _luaCore->mcpSettings().setChangedCallback(saveNow);
    _luaCore->secrets().setChangedCallback(saveNow);
    _luaCore->notifications().setChangedCallback([this]() { IndicateConfigChanged(); });
#ifdef LUA4RS_MCP
    _mcp = new McpServer(_luaCore->mcpSettings(), createLua4RSProtocol(_luaCore));
#endif

    start("Lua4RS");
}

p3Lua4RS::~p3Lua4RS()
{
    _luaCore->requestStop();
    fullstop();
#ifdef LUA4RS_MCP
    if(_mcp) _mcp->shutdown();
    delete _mcp;
#endif
    delete _luaCore;
}

// helper
RsTlvKeyValue push_int_value(const std::string& key, int value)
{
    RsTlvKeyValue kv;
    kv.key = key ;
    rs_sprintf(kv.value, "%d", value);

    return kv ;
}

RsTlvKeyValue push_uint_value(const std::string& key, uint value)
{
    RsTlvKeyValue kv;
    kv.key = key ;
    rs_sprintf(kv.value, "%d", value);

    return kv ;
}

int pop_int_value(const std::string& s)
{
    std::istringstream is(s) ;

    int val = 0;
    is >> val ;

    return val ;
}

uint pop_uint_value(const std::string& s)
{
    std::istringstream is(s) ;

    uint val = 0;
    is >> val ;

    return val ;
}

bool p3Lua4RS::saveList(bool& cleanup, std::list<RsItem*>& lst)
{
    // VOIP has it set to true -> can't be that wrong ....
    cleanup = true;

    RsConfigKeyValueSet *vitem = new RsConfigKeyValueSet;

    vitem->tlvkvs.pairs.push_back(push_int_value(L4RCONFIG_TIMER_STARTUP, _secondsToStarUpEvent));

    auto keyValues = _luaCore->trustStore().toKeyValues();
    for(const auto& kv : _luaCore->mcpSettings().toKeyValues()) keyValues.push_back(kv);
    for(const auto& kv : _luaCore->notifications().toKeyValues()) keyValues.push_back(kv);
    for(const auto& kv : keyValues) vitem->tlvkvs.pairs.push_back(RsTlvKeyValue(kv.first, kv.second));

    lst.push_back(vitem);

    // In an item of their own: an item that gets too large is dropped when it
    // is loaded, and the approvals must not go with it.
    const auto secrets = _luaCore->secrets().toKeyValues();
    if(!secrets.empty())
    {
        RsConfigKeyValueSet *secretItem = new RsConfigKeyValueSet;
        for(const auto& kv : secrets) secretItem->tlvkvs.pairs.push_back(RsTlvKeyValue(kv.first, kv.second));
        lst.push_back(secretItem);
    }

    return true;
}

bool p3Lua4RS::loadList(std::list<RsItem*>& load)
{
    for(std::list<RsItem*>::const_iterator it = load.begin(); it!=load.end(); ++it) {
        RsConfigKeyValueSet *vitem = dynamic_cast<RsConfigKeyValueSet*>(*it);
        if(vitem != NULL) {
            for(std::list<RsTlvKeyValue>::const_iterator kit = vitem->tlvkvs.pairs.begin(); kit != vitem->tlvkvs.pairs.end(); ++kit) {
                if(kit->key ==      L4RCONFIG_TIMER_STARTUP)
                    _secondsToStarUpEvent = std::max(0, pop_int_value(kit->value));
                else if(kit->key == L4RCONFIG_TIMER_TICK)
                    ; // ignored, see above
                else if(_luaCore->trustStore().fromKeyValue(kit->key, kit->value))
                    ; // script approval
                else if(_luaCore->mcpSettings().fromKeyValue(kit->key, kit->value))
                    ; // MCP endpoint
                else if(_luaCore->secrets().fromKeyValue(kit->key, kit->value))
                    ; // tokens for http.*
                else if(_luaCore->notifications().fromKeyValue(kit->key, kit->value))
                    ; // toaster switches
                else
                    RS_WARN("unknown key: ", kit->key);
	    }
	}

        delete vitem;
    }

    return true;
}

RsSerialiser *p3Lua4RS::setupSerialiser()
{
    RsSerialiser* rsSerialiser = new RsSerialiser();
    rsSerialiser->addSerialType(new RsGeneralConfigSerialiser());

    return rsSerialiser ;
}

void p3Lua4RS::threadTick()
{
    bool foundWork = false;

    // start up event
    if(!_startUpEventTriggered && (_initTime + _secondsToStarUpEvent) <= (uint)time(0))
    {
        struct LuaEvent *e = new LuaEvent();
        e->eventId = L4R_STARTUP;
        e->timeStamp = QDateTime::currentDateTime();

        _luaCore->processEvent(e);

        _startUpEventTriggered = true;
        foundWork |= true;
    }

    // timer tick every second
    if(_lastRun + 1 <= time(0))
    {
        struct LuaEvent *e = new LuaEvent();
        e->eventId = L4R_TIMERTICK;
        e->timeStamp = QDateTime::currentDateTime();
        // remove ms
        e->timeStamp.setTime(QTime(e->timeStamp.time().hour(), e->timeStamp.time().minute(), e->timeStamp.time().second()));

        _luaCore->processEvent(e);

        _lastRun = time(0);

        foundWork |= true;
    }

    // event queue
    foundWork |= _luaCore->processEventQueue();

    if (!foundWork)
        rstime::rs_usleep(250 * 1000);
}

LuaCore *p3Lua4RS::getCore()
{
    return _luaCore;
}

McpServer* p3Lua4RS::mcpServer()
{
    return _mcp;
}

uint p3Lua4RS::getSecondsToStarUpEvent() const
{
    return _secondsToStarUpEvent;
}

void p3Lua4RS::setSecondsToStarUpEvent(const uint& value)
{
    _secondsToStarUpEvent = value;
    IndicateConfigChanged();
}
