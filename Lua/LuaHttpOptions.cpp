#include "LuaHttpOptions.h"

#include <cstring>

#include <lua.hpp>

namespace {
// RFC 9110 token: what a header name may consist of.
bool tokenChar(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && std::strchr("!#$%&'*+-.^_`|~", c));
}

// Header names Qt manages itself: framing and connection (a script must not
// smuggle a second request or break the connection), Host (fixed by the URL),
// proxy headers (Tor nodes) and Accept-Encoding (Qt only decompresses what it
// asked for).
bool reservedName(const QByteArray& lower)
{
    static const char* const names[] = {
        "host", "content-length", "transfer-encoding", "connection", "keep-alive", "upgrade",
        "te", "trailer", "expect", "http2-settings", "accept-encoding"
    };
    for(const char* name : names)
        if(lower == name) return true;
    return lower.startsWith("proxy-");
}

// For error texts: the name itself if it is printable, else nothing.
QString quoted(const QByteArray& name)
{
    for(unsigned char c : name)
        if(c < 0x20 || c > 0x7e) return QString();
    return " '" + QString::fromLatin1(name) + "'";
}

// String or number at index, without letting Lua convert in place (that would
// allocate, and an allocation error would longjmp over our C++ objects).
bool headerValue(lua_State* L, int index, QByteArray& value)
{
    if(lua_type(L, index) == LUA_TSTRING)
    {
        size_t length = 0;
        const char* data = lua_tolstring(L, index, &length);
        value = QByteArray(data, int(length));
        return true;
    }
    if(lua_type(L, index) != LUA_TNUMBER) return false;
    if(lua_isinteger(L, index)) value = QByteArray::number(qlonglong(lua_tointeger(L, index)));
    else value = QByteArray::number(double(lua_tonumber(L, index)), 'g', 14); // as Lua's tostring
    return true;
}

bool readHeaders(lua_State* L, int table, LuaHttpOptions& options, QString& error)
{
    QList<QByteArray> seen;
    lua_pushnil(L);
    while(lua_next(L, table))
    {
        // key at -2, value at -1; lua_next is raw and needs the key unchanged.
        if(lua_type(L, -2) != LUA_TSTRING)
        { lua_pop(L, 2); error = "header names must be strings"; return false; }
        size_t length = 0;
        const char* data = lua_tolstring(L, -2, &length);
        const QByteArray name(data, int(length));
        QByteArray value;
        const bool isValue = headerValue(L, -1, value);
        lua_pop(L, 1);

        bool token = !name.isEmpty();
        for(unsigned char c : name) token = token && tokenChar(c);
        const QByteArray lower = name.toLower();
        if(!token || name.size() > LuaHttpOptions::kMaxNameLength)
            error = "invalid header name" + quoted(name);
        else if(reservedName(lower))
            error = "header" + quoted(name) + " is set by http.get itself";
        else if(seen.contains(lower))
            error = "header" + quoted(name) + " is given twice";
        else if(!isValue)
            error = "header" + quoted(name) + " needs a string or number value";
        else if(value.size() > LuaHttpOptions::kMaxValueLength)
            error = "header" + quoted(name) + " is longer than 4096 bytes";
        else if(seen.size() == LuaHttpOptions::kMaxHeaders)
            error = "more than 32 headers";
        else
        {
            for(unsigned char c : value)
                if((c < 0x20 && c != '\t') || c == 0x7f)
                { error = "header" + quoted(name) + " contains a control character"; break; }
        }
        if(!error.isEmpty()) { lua_pop(L, 1); return false; }

        seen.append(lower);
        if(lower == "authorization" || lower == "cookie") options.sameOriginRedirects = true;
        options.headers.append({name, value.trimmed()});
    }
    return true;
}
}

bool LuaHttpOptions::hasHeader(const QByteArray& name) const
{
    for(const auto& header : headers)
        if(header.first.compare(name, Qt::CaseInsensitive) == 0) return true;
    return false;
}

bool luaHttpOptions(lua_State* L, int index, LuaHttpOptions& options, QString& error)
{
    if(lua_isnoneornil(L, index)) return true;
    if(!lua_istable(L, index)) { error = "options table expected, e.g. {headers = {...}}"; return false; }
    index = lua_absindex(L, index);
    lua_pushnil(L);
    while(lua_next(L, index))
    {
        size_t length = 0;
        const bool isHeaders = lua_type(L, -2) == LUA_TSTRING &&
                               std::strcmp(lua_tolstring(L, -2, &length), "headers") == 0 && length == 7;
        if(!isHeaders) { lua_pop(L, 2); error = "unknown option (known: headers)"; return false; }
        if(!lua_istable(L, -1)) { lua_pop(L, 2); error = "headers must be a table of name = value"; return false; }
        if(!readHeaders(L, lua_gettop(L), options, error)) { lua_pop(L, 2); return false; }
        lua_pop(L, 1);
    }
    return true;
}
