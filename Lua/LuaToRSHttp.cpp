#include <QNetworkProxy>
#include <QNetworkRequest>
#include <QUrl>

#include <retroshare/rsinit.h>
#include <retroshare/rspeers.h>

#include "LuaCore.h"
#include "LuaHttpOptions.h"
#include "LuaJsonApi.h"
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
        error = "http.get is not available: this hidden node has no Tor proxy";
        return false;
    }
    proxy = QNetworkProxy(QNetworkProxy::Socks5Proxy, QString::fromStdString(address), port);
    // Names are resolved by Tor, not by the local DNS server.
    proxy.setCapabilities(proxy.capabilities() | QNetworkProxy::HostNameLookupCapability);
    return true;
}

// Error message or empty; the response is only valid without an error.
LuaHttpResponse httpGet(const QString& text, const LuaHttpOptions& options)
{
    LuaHttpResponse response;
    const QUrl url(text, QUrl::StrictMode);
    // https only: keeps scripts away from the local JSON API and MCP endpoint.
    if(!url.isValid() || url.scheme() != "https" || url.host().isEmpty() || !url.userInfo().isEmpty())
    {
        response.error = "http.get expects an https:// URL without credentials";
        return response;
    }
    QNetworkProxy proxy;
    bool useProxy = false;
    if(!httpProxy(proxy, useProxy, response.error)) return response;
    QNetworkRequest request(url);
    // Some servers (e.g. Flickr's CDN) reject Qt's default "Mozilla/5.0".
    // Firefox ESR, the base of Tor Browser: stays current for about a year; update with each new ESR.
    if(!options.hasHeader("User-Agent"))
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:153.0) Gecko/20100101 Firefox/153.0"));
    for(const auto& header : options.headers) request.setRawHeader(header.first, header.second);
    // Else Qt replaces the script's Cookie header with the cookies of this run.
    // Cookies the server sets are still kept.
    if(options.hasHeader("Cookie"))
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    // Follows https -> https only. Qt sends the script's headers on to the redirect
    // target, so with credentials among them only to the same origin.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, options.sameOriginRedirects
                         ? QNetworkRequest::SameOriginRedirectPolicy : QNetworkRequest::NoLessSafeRedirectPolicy);
    // Connection and cookies are kept for the rest of this run only.
    response = luaHttpRequest(request, nullptr, 10000, "http.get", useProxy ? &proxy : nullptr, true);
    // Qt reports a blocked redirect as the redirect's status: say why.
    if(options.sameOriginRedirects && response.status >= 300 && response.status < 400)
        response.error += "; with an Authorization or Cookie header, redirects to another host are not followed";
    return response;
}
}

extern "C" {

    // http.get("https://..." [, {headers = {...}}]) -> body, nil, status or nil, error, status
    int http_get(lua_State* L)
    {
        size_t length = 0;
        const char* url = luaL_checklstring(L, 1, &length);
        {
            LuaHttpOptions options;
            QString optionsError;
            if(luaHttpOptions(L, 2, options, optionsError))
            {
                const LuaHttpResponse response = httpGet(QString::fromUtf8(url, int(length)), options);
                if(response.error.isEmpty())
                {
                    lua_pushlstring(L, response.body.constData(), size_t(response.body.size()));
                    lua_pushnil(L);
                }
                else
                {
                    const QByteArray error = response.error.toUtf8();
                    lua_pushnil(L);
                    lua_pushlstring(L, error.constData(), size_t(error.size()));
                }
                lua_pushinteger(L, response.status);
                return 3;
            }
            const QByteArray error = optionsError.toUtf8();
            lua_pushlstring(L, error.constData(), size_t(error.size()));
        }
        // Raised outside the block above: no C++ objects alive (see ARCHITECTURE.md).
        return luaL_argerror(L, 2, lua_tostring(L, -1));
    }
}
