#include <QNetworkProxy>
#include <QNetworkRequest>

#include <retroshare/rsinit.h>
#include <retroshare/rspeers.h>

#include "LuaCore.h"
#include "LuaHttpOptions.h"
#include "LuaJsonApi.h"
#include "LuaSecrets.h"
#include "LuaToRS.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

namespace {
// Hidden nodes must not reveal their address: Tor nodes use the Tor proxy, others
// (I2P) have no way to the web. Returns false if no request may be sent.
bool httpProxy(QNetworkProxy& proxy, bool& useProxy, QString& error)
{
    useProxy = RsAccounts::isHiddenNode();
    if(!useProxy) return true;
    RsPeerDetails own;
    std::string address;
    uint16_t port = 0;
    uint32_t status = 0;
    if(rsPeers->getPeerDetails(rsPeers->getOwnId(), own) && own.hiddenType == RS_HIDDEN_TYPE_TOR)
        rsPeers->getProxyServer(RS_HIDDEN_TYPE_TOR, address, port, status);
    if(address.empty() || port == 0)
    {
        error = "is not available: this hidden node has no Tor proxy";
        return false;
    }
    proxy = QNetworkProxy(QNetworkProxy::Socks5Proxy, QString::fromStdString(address), port);
    // Names are resolved by Tor, not by the local DNS server.
    proxy.setCapabilities(proxy.capabilities() | QNetworkProxy::HostNameLookupCapability);
    return true;
}

// Sends the request of the function named label. Connection and cookies are kept
// for the rest of this run only.
LuaHttpResponse httpSend(LuaHttpOptions options, const QString& label)
{
    LuaHttpResponse response;
    LuaSecret secret;
    if(!options.secret.isEmpty())
    {
        const QString name = QString::fromUtf8(options.secret.constData(), options.secret.size());
        if(!LuaSecrets::validName(name)) response.error = "secret is not a valid name";
        else if(!L4R::L4RConfig->getCore()->secrets().find(name, secret))
            response.error = "no secret named '" + name + "': the user can add it in RetroShare's settings, page Lua4RS";
        else luaHttpApplySecret(options, secret, response.error);
        if(!response.error.isEmpty())
        {
            response.error = label + ": " + response.error;
            return response;
        }
    }
    QNetworkRequest request;
    QNetworkProxy proxy;
    bool useProxy = false;
    if(!luaHttpPrepare(options, request, response.error) || !httpProxy(proxy, useProxy, response.error))
    {
        response.error = label + " " + response.error;
        return response;
    }
    response = luaHttpRequest(request, options.method, options.body, 10000, label, useProxy ? &proxy : nullptr, true);
    // Qt reports a blocked redirect as the redirect's status: say why.
    if(!response.error.isEmpty() && response.status >= 300 && response.status < 400)
    {
        if(!options.followsRedirects()) response.error += "; redirects are only followed for GET and HEAD";
        else if(options.sameOriginRedirects)
            response.error += "; with a secret or a header for credentials (Authorization, Cookie, ...Key, ...Token), redirects to another host are not followed";
    }
    if(!options.secret.isEmpty()) luaHttpRedact(response, secret);
    return response;
}

void pushBytes(lua_State* L, const QByteArray& bytes)
{
    lua_pushlstring(L, bytes.constData(), size_t(bytes.size()));
}

// nil, error, status
int pushHttpError(lua_State* L, const LuaHttpResponse& response)
{
    lua_pushnil(L);
    pushBytes(L, response.error.toUtf8());
    lua_pushinteger(L, response.status);
    return 3;
}

// body, nil, status or nil, error, status
int pushHttpBody(lua_State* L, const LuaHttpResponse& response)
{
    if(!response.error.isEmpty()) return pushHttpError(L, response);
    pushBytes(L, response.body);
    lua_pushnil(L);
    lua_pushinteger(L, response.status);
    return 3;
}
}

// Argument errors are raised outside the blocks: no C++ objects alive then (see ARCHITECTURE.md).
extern "C" {

    // http.get("https://..." [, {headers = {...}, secret = "name"}]) -> body, nil, status or nil, error, status
    int http_get(lua_State* L)
    {
        size_t length = 0;
        const char* url = luaL_checklstring(L, 1, &length);
        {
            LuaHttpOptions options;
            QString error;
            options.url = QByteArray(url, int(length));
            if(luaHttpOptions(L, 2, options, error)) return pushHttpBody(L, httpSend(options, "http.get"));
            pushBytes(L, error.toUtf8());
        }
        return luaL_argerror(L, 2, lua_tostring(L, -1));
    }

    // http.post("https://...", body [, {headers = {...}, secret = "name"}]) -> like http.get
    int http_post(lua_State* L)
    {
        size_t length = 0;
        const char* url = luaL_checklstring(L, 1, &length);
        int wrong = 2;
        {
            LuaHttpOptions options;
            QString error;
            options.method = "POST";
            options.url = QByteArray(url, int(length));
            if(luaHttpBody(L, 2, options, error))
            {
                wrong = 3;
                if(luaHttpOptions(L, 3, options, error)) return pushHttpBody(L, httpSend(options, "http.post"));
            }
            pushBytes(L, error.toUtf8());
        }
        return luaL_argerror(L, wrong, lua_tostring(L, -1));
    }

    // http.request({url = "https://...", method = "PUT", headers = {...}, body = ..., secret = "name"})
    //   -> {ok = , status = , headers = {}, body = } for every answer of the server,
    //      or nil, error, status if there is no complete one
    int http_request(lua_State* L)
    {
        {
            LuaHttpOptions options;
            QString error;
            if(luaHttpRequestTable(L, 1, options, error))
            {
                const LuaHttpResponse response = httpSend(options, "http.request");
                if(!response.complete) return pushHttpError(L, response);
                lua_createtable(L, 0, 4);
                lua_pushboolean(L, response.error.isEmpty());  lua_setfield(L, -2, "ok");
                lua_pushinteger(L, response.status);           lua_setfield(L, -2, "status");
                pushBytes(L, response.body);                   lua_setfield(L, -2, "body");
                lua_createtable(L, 0, int(response.headers.size()));
                for(const auto& header : response.headers)
                {
                    pushBytes(L, header.first.toLower());
                    pushBytes(L, header.second);
                    lua_rawset(L, -3);
                }
                lua_setfield(L, -2, "headers");
                return 1;
            }
            pushBytes(L, error.toUtf8());
        }
        return luaL_argerror(L, 1, lua_tostring(L, -1));
    }
}
