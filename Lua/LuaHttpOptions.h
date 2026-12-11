#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

struct lua_State;

// Options of http.get(url, {headers = {...}}). Independent of RetroShare
// headers and libraries: tests/http checks them without a running node.
struct LuaHttpOptions
{
    static const int kMaxHeaders = 32;
    static const int kMaxNameLength = 64;
    static const int kMaxValueLength = 4096;

    QList<QPair<QByteArray, QByteArray>> headers; // checked: valid name, no control characters
    // Authorization or Cookie set: redirects must stay on the same origin, else
    // Qt would send them on to another host.
    bool sameOriginRedirects = false;

    bool hasHeader(const QByteArray& name) const; // case-insensitive
};

// Reads the options table at index; none or nil leaves the defaults. Returns
// false with an error text for a malformed table. Raises no Lua error and runs
// no Lua code (raw access only), so callers may hold C++ objects meanwhile.
bool luaHttpOptions(lua_State* L, int index, LuaHttpOptions& options, QString& error);
