#include <QNetworkProxy>
#include <QNetworkRequest>
#include <QUrl>

#include <retroshare/rsinit.h>
#include <retroshare/rspeers.h>

#include "LuaCore.h"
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
LuaHttpResponse httpGet(const QString& text)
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
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:153.0) Gecko/20100101 Firefox/153.0"));
    // Follows https -> https only.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    // Connection and cookies are kept for the rest of this run only.
    return luaHttpRequest(request, nullptr, 10000, "http.get", useProxy ? &proxy : nullptr, true);
}
}

extern "C" {

    // http.get("https://...") -> body, nil, status or nil, error, status
    int http_get(lua_State* L)
    {
        size_t length = 0;
        const char* url = luaL_checklstring(L, 1, &length);
        const LuaHttpResponse response = httpGet(QString::fromUtf8(url, int(length)));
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
}
