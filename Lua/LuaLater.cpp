#include "LuaLater.h"

#include <algorithm>
#include <cmath>

#include <lua.hpp>

namespace {
char registryKey;
}

void LuaLater::begin(const QString& script, const QString& code, bool allowed)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _script = script;
    _code = code;
    _active = true;
    _allowed = allowed;
    _startGeneration = _generation[script];
    _called = false;
    _requested = false;
    _requestSeconds = 0;
    _raised = false;
}

LuaLater::Outcome LuaLater::end(bool ok, const QString& savedCode, bool scriptExists, double minSeconds)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _active = false;
    if(!_called) return Outcome::None;
    if(!_allowed) return Outcome::NotAllowed;
    if(!ok) return Outcome::FailedRun;
    if(_generation[_script] != _startGeneration) return Outcome::CancelledMeanwhile;
    if(!_requested)
    {
        _planned.erase(_script);
        return Outcome::Cancelled;
    }
    if(!scriptExists || savedCode != _code) return Outcome::NotSaved;
    if(_requestSeconds < minSeconds)
    {
        _requestSeconds = minSeconds;
        _raised = true;
    }
    const qint64 ms = qint64(std::llround(_requestSeconds * 1000));
    Planned planned;
    planned.due = QDateTime::currentDateTimeUtc().addMSecs(ms);
    planned.steadyDue = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    planned.code = _code;
    _planned[_script] = planned;
    return Outcome::Planned;
}

std::optional<std::pair<QString, LuaLater::Planned>> LuaLater::takeDue(const QDateTime& nowUtc, SteadyTime nowSteady)
{
    std::lock_guard<std::mutex> lock(_mutex);
    auto best = _planned.end();
    for(auto it = _planned.begin(); it != _planned.end(); ++it)
    {
        if(it->second.due > nowUtc && it->second.steadyDue > nowSteady) continue;
        if(best == _planned.end() || it->second.steadyDue < best->second.steadyDue) best = it;
    }
    if(best == _planned.end()) return std::nullopt;
    std::pair<QString, Planned> due(best->first, best->second);
    _planned.erase(best);
    return due;
}

bool LuaLater::cancel(const QString& name)
{
    std::lock_guard<std::mutex> lock(_mutex);
    ++_generation[name];
    return _planned.erase(name) > 0;
}

int LuaLater::cancelAll()
{
    std::lock_guard<std::mutex> lock(_mutex);
    const int count = int(_planned.size());
    for(auto& generation : _generation) ++generation.second; // includes a running script
    _planned.clear();
    return count;
}

std::map<QString, QDateTime> LuaLater::planned() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::map<QString, QDateTime> result;
    for(const auto& entry : _planned) result[entry.first] = entry.second.due;
    return result;
}

bool LuaLater::wasCalled() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _called;
}

bool LuaLater::isPlanned(const QString& name) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _planned.count(name) > 0;
}

void LuaLater::install(lua_State* L, LuaLater* later)
{
    lua_pushlightuserdata(L, later);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &registryKey);
}

LuaLater* LuaLater::from(lua_State* L)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, &registryKey);
    auto later = static_cast<LuaLater*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return later;
}

// Lua errors longjmp over C++ frames: no C++ objects with destructors may be
// alive at luaL_error / luaL_argerror.
int LuaLater::luaRunLater(lua_State* L)
{
    LuaLater* later = from(L);
    if(!later) return luaL_error(L, "runLater is not available");
    const bool cancel = lua_isnoneornil(L, 1);
    double seconds = 0;
    if(!cancel)
    {
        seconds = double(luaL_checknumber(L, 1));
        if(!(seconds >= kMinSeconds && seconds <= kMaxSeconds))
            return luaL_argerror(L, 1, "seconds must be between 1 and 86400 (one day), or nil to cancel");
    }
    bool hadPrevious = false;
    double previous = 0;
    bool outsideRun = false;
    {
        std::lock_guard<std::mutex> lock(later->_mutex);
        if(!later->_active) outsideRun = true;
        else
        {
            if(later->_called)
            {
                hadPrevious = later->_requested;
                previous = later->_requestSeconds;
            }
            else
            {
                const auto it = later->_planned.find(later->_script);
                if(it != later->_planned.end())
                {
                    hadPrevious = true;
                    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                        it->second.steadyDue - std::chrono::steady_clock::now()).count();
                    const qint64 wallLeft = QDateTime::currentDateTimeUtc().msecsTo(it->second.due);
                    previous = std::max<double>(0, double(std::min<qint64>(left, wallLeft)) / 1000);
                }
            }
            later->_called = true;
            later->_requested = !cancel;
            later->_requestSeconds = seconds;
        }
    }
    if(outsideRun) return luaL_error(L, "runLater only works while a script runs");
    if(!hadPrevious) lua_pushnil(L);
    else lua_pushinteger(L, lua_Integer(std::ceil(previous)));
    return 1;
}
