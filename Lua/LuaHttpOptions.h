#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

struct LuaHttpResponse;
struct LuaSecret;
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
    QByteArray secret;         // name of the secret to put in for {{secret}}; empty: none
    // Cookie, a header for credentials (Authorization, ...Key, ...Token)
    // or a secret: redirects must stay on the same origin, else Qt would send
    // them on to another host.
    bool sameOriginRedirects = false;

    bool hasHeader(const QByteArray& name) const; // case-insensitive
    // Only GET and HEAD: the body must not reach another host, and Qt would
    // turn a redirected POST into a GET.
    bool followsRedirects() const { return method == "GET" || method == "HEAD"; }
};

// These read arguments of the bindings. They return false with an error text if
// something is malformed, raise no Lua error and run no Lua code (raw access
// only), so callers may hold C++ objects meanwhile.

// {headers = {...}, secret = "..."} of http.get and http.post; none or nil leaves the defaults.
bool luaHttpOptions(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// Body: a string as it is, or a table, sent as JSON.
bool luaHttpBody(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// {url = "...", method = "...", headers = {...}, body = ..., secret = "..."} of http.request.
bool luaHttpRequestTable(lua_State* L, int index, LuaHttpOptions& options, QString& error);

// Puts the secret in for the placeholder {{secret}}; before luaHttpPrepare. Only
// where a token belongs, and exactly once: in the header Authorization or one
// whose name ends with "key" or "token", or in the first segment of the URL's
// path (/bot{{secret}}/...). Elsewhere the text stays as it is: a title, query
// or body can hold text from other people, or be shown to them by the service.
// Returns false with an error text if there is no such place, or if the URL
// does not belong to the host of the secret.
bool luaHttpApplySecret(LuaHttpOptions& options, const LuaSecret& secret, QString& error);

// Replaces the value in the answer and error text by [secret:name], in case the
// service repeats it: as it is, escaped as in JSON, or percent-encoded. Helps
// against accidents only, there are other encodings (HTML, Base64).
void luaHttpRedact(LuaHttpResponse& response, const LuaSecret& secret);

// Checks the URL and fills the request: headers, cookies, redirects. https
// only, which keeps scripts away from the local JSON API and MCP endpoint;
// tests pass another scheme.
bool luaHttpPrepare(const LuaHttpOptions& options, QNetworkRequest& request, QString& error,
                    const QString& scheme = QStringLiteral("https"));
