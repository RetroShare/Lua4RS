#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

struct lua_State;
class QNetworkRequest;

// What a script wants to send with http.get, http.post and http.request.
// Independent of RetroShare headers and libraries: tests/http checks it
// without a running node.
struct LuaHttpOptions
{
    static const int kMaxHeaders = 32;
    static const int kMaxNameLength = 64;
    static const int kMaxValueLength = 4096;
    static const int kMaxBody = 8 * 1024 * 1024;

    QByteArray method = "GET"; // upper case, one of the supported ones
    QByteArray url;            // as given, checked by luaHttpPrepare
    QList<QPair<QByteArray, QByteArray>> headers; // checked: valid name, no control characters
    QByteArray body;
    QByteArray bodyType;       // Content-Type unless the script sets one; empty: no body given
    // Authorization or Cookie set: redirects must stay on the same origin, else
    // Qt would send them on to another host.
    bool sameOriginRedirects = false;

    bool hasHeader(const QByteArray& name) const; // case-insensitive
    // Only GET and HEAD: the body must not reach another host, and Qt would
    // turn a redirected POST into a GET.
    bool followsRedirects() const { return method == "GET" || method == "HEAD"; }
};

// These read arguments of the bindings. They return false with an error text if
// something is malformed, raise no Lua error and run no Lua code (raw access
// only), so callers may hold C++ objects meanwhile.

// {headers = {...}} of http.get and http.post; none or nil leaves the defaults.
bool luaHttpOptions(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// Body: a string as it is, or a table, sent as JSON.
bool luaHttpBody(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// {url = "...", method = "...", headers = {...}, body = ...} of http.request.
bool luaHttpRequestTable(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// Checks the URL and fills the request: headers, cookies, redirects. https
// only, which keeps scripts away from the local JSON API and MCP endpoint;
// tests pass another scheme.
bool luaHttpPrepare(const LuaHttpOptions& options, QNetworkRequest& request, QString& error,
                    const QString& scheme = QStringLiteral("https"));
