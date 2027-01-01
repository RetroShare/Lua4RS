#include "LuaHttpOptions.h"

#include <cstring>

#include <QNetworkRequest>
#include <QUrl>

#include <lua.hpp>

#include "LuaJsonApi.h"
#include "LuaSecrets.h"

namespace {
const QByteArray kPlaceholder = "{{secret}}";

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

// Headers made for credentials: services do not show their content to others.
bool credentialHeader(const QByteArray& name)
{
    const QByteArray lower = name.toLower();
    return lower == "authorization" || lower.endsWith("key") || lower.endsWith("token");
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
            error = "header" + quoted(name) + " cannot be set by a script";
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
        if(credentialHeader(lower) || lower == "cookie") options.sameOriginRedirects = true;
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

namespace {
// Reads a table whose keys must all be known: read(key) gets the value at the
// top of the stack; it returns false with an error text, or sets known to false.
template<typename Read>
bool readTable(lua_State* L, int index, const char* knownKeys, QString& error, Read read)
{
    index = lua_absindex(L, index);
    lua_pushnil(L);
    while(lua_next(L, index))
    {
        size_t length = 0;
        QByteArray key;
        if(lua_type(L, -2) == LUA_TSTRING)
        {
            const char* data = lua_tolstring(L, -2, &length);
            key = QByteArray(data, int(length));
        }
        bool known = true;
        const bool ok = read(key, known);
        if(!known) error = QString("unknown option (known: %1)").arg(knownKeys);
        if(!ok || !known) { lua_pop(L, 2); return false; }
        lua_pop(L, 1);
    }
    return true;
}

bool headersField(lua_State* L, LuaHttpOptions& options, QString& error)
{
    if(lua_istable(L, -1)) return readHeaders(L, lua_gettop(L), options, error);
    error = "headers must be a table of name = value";
    return false;
}

bool stringField(lua_State* L, const char* name, QByteArray& value, QString& error)
{
    if(lua_type(L, -1) != LUA_TSTRING) { error = QString("%1 must be a string").arg(name); return false; }
    size_t length = 0;
    const char* data = lua_tolstring(L, -1, &length);
    value = QByteArray(data, int(length));
    return true;
}

bool secretField(lua_State* L, LuaHttpOptions& options, QString& error)
{
    if(!stringField(L, "secret", options.secret, error)) return false;
    if(options.secret.isEmpty()) error = "secret must not be empty";
    options.sameOriginRedirects = true;
    return error.isEmpty();
}

// Unreserved characters and ":" mean the same in every part of a path.
bool plainInPath(const QByteArray& value)
{
    for(unsigned char c : value)
        if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("-._~:", c)))
            return false;
    return true;
}
}

bool luaHttpOptions(lua_State* L, int index, LuaHttpOptions& options, QString& error)
{
    if(lua_isnoneornil(L, index)) return true;
    if(!lua_istable(L, index)) { error = "options table expected, e.g. {headers = {...}}"; return false; }
    return readTable(L, index, "headers, secret", error, [&](const QByteArray& key, bool& known) {
        if(key == "secret") return secretField(L, options, error);
        known = key == "headers";
        return known && headersField(L, options, error);
    });
}

bool luaHttpBody(lua_State* L, int index, LuaHttpOptions& options, QString& error)
{
    if(lua_type(L, index) == LUA_TSTRING)
    {
        size_t length = 0;
        const char* data = lua_tolstring(L, index, &length);
        if(length > size_t(LuaHttpOptions::kMaxBody)) { error = "body is longer than 8 MiB"; return false; }
        options.body = QByteArray(data, int(length));
        options.bodyType = "text/plain; charset=utf-8";
        return true;
    }
    if(!lua_istable(L, index)) { error = "body must be a string, or a table to send as JSON"; return false; }
    if(!luaToJsonText(L, index, options.body, error)) { error = "body: " + error; return false; }
    if(options.body.size() > LuaHttpOptions::kMaxBody) { error = "body is longer than 8 MiB"; return false; }
    options.bodyType = "application/json";
    return true;
}

bool luaHttpRequestTable(lua_State* L, int index, LuaHttpOptions& options, QString& error)
{
    if(!lua_istable(L, index))
    { error = "table expected, e.g. {method = \"POST\", url = \"https://...\", body = \"...\"}"; return false; }
    const bool ok = readTable(L, index, "url, method, headers, body, secret", error, [&](const QByteArray& key, bool& known) {
        if(key == "url") return stringField(L, "url", options.url, error);
        if(key == "method") return stringField(L, "method", options.method, error);
        if(key == "headers") return headersField(L, options, error);
        if(key == "body") return luaHttpBody(L, -1, options, error);
        if(key == "secret") return secretField(L, options, error);
        known = false;
        return false;
    });
    if(!ok) return false;
    options.method = options.method.toUpper();
    static const char* const methods[] = { "GET", "HEAD", "POST", "PUT", "PATCH", "DELETE" };
    bool supported = false;
    for(const char* method : methods) supported = supported || options.method == method;
    if(options.url.isEmpty()) error = "url is missing";
    else if(!supported) error = "method must be GET, HEAD, POST, PUT, PATCH or DELETE";
    else if(options.followsRedirects() && !options.bodyType.isEmpty()) error = "GET and HEAD requests have no body";
    return error.isEmpty();
}

bool luaHttpApplySecret(LuaHttpOptions& options, const LuaSecret& secret, QString& error)
{
    // First segment of the path, on the text: braces are no valid URL.
    const int scheme = options.url.indexOf("://");
    int from = scheme < 0 ? int(options.url.size()) : scheme + 3;
    while(from < options.url.size() && !std::strchr("/?#", options.url[from])) ++from;
    int to = from;
    if(from < options.url.size() && options.url[from] == '/')
        for(++to; to < options.url.size() && !std::strchr("/?#", options.url[to]); ) ++to;
    const QByteArray segment = options.url.mid(from, to - from);

    int count = int(segment.count(kPlaceholder));
    const bool inUrl = count > 0;
    for(const auto& header : options.headers)
        if(credentialHeader(header.first)) count += int(header.second.count(kPlaceholder));
    if(count != 1)
    {
        error = count ? "{{secret}} must occur only once in the request"
                      : "{{secret}} is missing: with the option secret it must be in the header Authorization or one "
                        "ending with Key or Token, or in the first part of the URL's path";
        return false;
    }
    if(inUrl && !plainInPath(secret.value))
    {
        error = "the secret '" + secret.name + "' has characters that are not allowed in a URL";
        return false;
    }

    LuaHttpOptions result = options;
    if(inUrl)
    {
        QByteArray filled = segment;
        result.url.replace(from, to - from, filled.replace(kPlaceholder, secret.value));
    }
    for(auto& header : result.headers)
    {
        if(!credentialHeader(header.first)) continue;
        header.second.replace(kPlaceholder, secret.value);
        if(header.second.size() > LuaHttpOptions::kMaxValueLength)
        { error = "header" + quoted(header.first) + " is longer than 4096 bytes"; return false; }
    }
    // The finished URL, as luaHttpPrepare will read it.
    const QUrl url(QString::fromUtf8(result.url.constData(), result.url.size()), QUrl::StrictMode);
    if(!url.isValid() || LuaSecrets::hostOf(url) != secret.host)
    {
        error = url.isValid() ? "the secret '" + secret.name + "' may only be sent to " + secret.host
                              : QString("expects an https:// URL without credentials");
        return false;
    }
    result.sameOriginRedirects = true;
    options = result;
    return true;
}

void luaHttpRedact(LuaHttpResponse& response, const LuaSecret& secret)
{
    const QByteArray shown = "[secret:" + secret.name.toLatin1() + "]";
    QByteArray json = secret.value;
    json.replace("\\", "\\\\").replace("\"", "\\\"");
    QByteArray jsonSlash = json; // as PHP writes it
    jsonSlash.replace("/", "\\/");
    QList<QByteArray> forms;
    for(const QByteArray& form : { secret.value, json, jsonSlash, secret.value.toPercentEncoding() })
        if(!forms.contains(form)) forms.append(form);
    for(const QByteArray& form : forms)
    {
        response.error.replace(QString::fromLatin1(form), QString::fromLatin1(shown));
        response.body.replace(form, shown);
        for(auto& header : response.headers) header.second.replace(form, shown);
    }
}

bool luaHttpPrepare(const LuaHttpOptions& options, QNetworkRequest& request, QString& error, const QString& scheme)
{
    const QUrl url(QString::fromUtf8(options.url.constData(), options.url.size()), QUrl::StrictMode);
    if(!url.isValid() || url.scheme() != scheme || url.host().isEmpty() || !url.userInfo().isEmpty())
    {
        error = "expects an https:// URL without credentials";
        return false;
    }
    request = QNetworkRequest(url);
    // Some servers (e.g. Flickr's CDN) reject Qt's default "Mozilla/5.0".
    // Firefox ESR, the base of Tor Browser: stays current for about a year; update with each new ESR.
    if(!options.hasHeader("User-Agent"))
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:153.0) Gecko/20100101 Firefox/153.0"));
    if(!options.bodyType.isEmpty() && !options.hasHeader("Content-Type"))
        request.setRawHeader("Content-Type", options.bodyType);
    for(const auto& header : options.headers) request.setRawHeader(header.first, header.second);
    // Else Qt replaces the script's Cookie header with the cookies of this run.
    // Cookies the server sets are still kept.
    if(options.hasHeader("Cookie"))
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    // Follows https -> https only. Qt sends the script's headers on to the redirect
    // target, so with credentials among them only to the same origin.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         !options.followsRedirects() ? QNetworkRequest::ManualRedirectPolicy
                         : options.sameOriginRedirects ? QNetworkRequest::SameOriginRedirectPolicy
                         : QNetworkRequest::NoLessSafeRedirectPolicy);
    return true;
}
