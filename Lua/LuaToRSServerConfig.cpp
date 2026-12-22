#include <retroshare/rsconfig.h>

#include "LuaCore.h"
#include "LuaToRS.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

extern "C" {
    //	/* Operating Mode */
    int config_getOperatingMode(lua_State* L)
    {
        const RsOpMode opMode = rsConfig->getOperatingMode();
        lua_pushinteger(L, static_cast<lua_Integer>(opMode));

        std::string opModeS = "";
        switch (opMode) {
        case RsOpMode::FULL:
            opModeS = "full";
            break;
        case RsOpMode::NOTURTLE:
            opModeS = "noturtle";
            break;
        case RsOpMode::MINIMAL:
            opModeS = "minimal";
            break;
        case RsOpMode::GAMING:
            opModeS = "gaming";
            break;
        default:
            // return without the string
            return 1;
            break;
        }
        lua_pushstring(L, opModeS.c_str());
        return 2;
    }

    int config_setOperatingMode(lua_State* L)
    {
        if( getArgCount(L) != 1)
            return 0;

        RsOpMode opMode = static_cast<RsOpMode>(0);
        // check for int first! a int can easyly be converted to a string (lua_isstring() returned true even for numbers)
        if(lua_isnumber(L, 1))
        {
            const int opModeI = luaL_checkinteger(L, 1);
            switch (opModeI) {
            case 1:
                opMode = RsOpMode::FULL;
                break;
            case 2:
                opMode = RsOpMode::NOTURTLE;
                break;
            case 3:
                opMode = RsOpMode::GAMING;
                break;
            case 4:
                opMode = RsOpMode::MINIMAL;
                break;
            default:
                // opMode = 0
                break;
            }
        } else {
            const std::string opModeS = luaL_checkstring(L, 1);

            if(opModeS == "full")
                opMode = RsOpMode::FULL;
            else if (opModeS == "noturtle")
                opMode = RsOpMode::NOTURTLE;
            else if (opModeS == "minimal")
                opMode = RsOpMode::MINIMAL;
            else if (opModeS == "gaming")
                opMode = RsOpMode::GAMING;
            // else opMode = 0
        }

        if(opMode == static_cast<RsOpMode>(0))
            // somthing went wrong
            return 0;

        rsConfig->setOperatingMode(opMode);
        return 0;
    }

    // download / upload speed
    int config_setMaxDataRates(lua_State* L)
    {
        if( getArgCount(L) != 2)
            return 0;

        luaL_checktype(L, 1, LUA_TNUMBER);
        luaL_checktype(L, 2, LUA_TNUMBER);

        int kbDown = luaL_checkinteger(L, 1);
        int kbUp = luaL_checkinteger(L, 2);

        rsConfig->SetMaxDataRates(kbDown, kbUp);
        return 0;
    }

    int config_getMaxDataRates(lua_State* L)
    {
        int kbDown, kbUp;
        rsConfig->GetMaxDataRates(kbDown, kbUp);
        lua_pushinteger(L, kbDown);
        lua_pushinteger(L, kbUp);
        return 2;
    }

    int config_getCurrentDataRates(lua_State* L)
    {
        float kbDown, kbUp;
        rsConfig->GetCurrentDataRates(kbDown, kbUp);
        lua_pushnumber(L, kbDown);
        lua_pushnumber(L, kbUp);
        return 2;
    }

    // config.getTrafficSum() -> bytes received, bytes sent since RetroShare started
    int config_getTrafficSum(lua_State* L)
    {
        uint64_t in = 0, out = 0;
        rsConfig->GetTrafficSum(in, out);
        lua_pushinteger(L, lua_Integer(in));
        lua_pushinteger(L, lua_Integer(out));
        return 2;
    }

    // config.getAllBandwidthRates() -> { [SSL id] = { rateIn, rateOut, totalIn, totalOut } }
    // for the connected friends. Rates in kB/s, totals in bytes over the current
    // connection: a friend is missing while disconnected and may start again at 0.
    int config_getAllBandwidthRates(lua_State* L)
    {
        std::map<RsPeerId, RsConfigDataRates> rates;
        rsConfig->getAllBandwidthRates(rates);
        lua_createtable(L, 0, int(rates.size()));
        for(const auto& entry : rates)
        {
            lua_createtable(L, 0, 4);
            lua_pushnumber(L, entry.second.mRateIn);                 lua_setfield(L, -2, "rateIn");
            lua_pushnumber(L, entry.second.mRateOut);                lua_setfield(L, -2, "rateOut");
            lua_pushinteger(L, lua_Integer(entry.second.mTotalIn));  lua_setfield(L, -2, "totalIn");
            lua_pushinteger(L, lua_Integer(entry.second.mTotalOut)); lua_setfield(L, -2, "totalOut");
            lua_setfield(L, -2, entry.first.toStdString().c_str());
        }
        return 1;
    }
}


// TODO: not bound yet, possibly useful (see retroshare/rsconfig.h):
//   read:  getNetState, getNetworkMode, getNatTypeMode, getNatHoleMode, getConnectModes
//          ("NAT or DHT broken" alerts), getTotalBandwidthRates, getUserLevel
//   getConfigNetStatus: read, but the external address rather sensitive
// Not getCumulativeTrafficByPeer/ByService/getTotalCumulativeTraffic: each call
// adds only the traffic of the last second (pqistreamer's previous chunk) and
// nothing is saved, so the result depends on how often it is called. Use
// getTrafficSum and getAllBandwidthRates and keep totals in the store instead.
