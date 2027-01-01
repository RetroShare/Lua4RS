// Tests for http.get, http.post and http.request: arguments, and real requests
// to a server in this process. No RetroShare or network needed.
// Build: qmake http.pro && make && ./tst_http
#include <atomic>
#include <cstdio>
#include <functional>
#include <future>
#include <thread>

#include <QCoreApplication>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <lua.hpp>

#include "LuaHttpOptions.h"
#include "LuaJsonApi.h"
#include "LuaSecrets.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

// Evaluates code (an expression for the options argument) and reads it as
// http.get would. Returns "" on success, else the error text. The stack must
// be as before, also after an error.
using Reader = bool (*)(lua_State*, int, LuaHttpOptions&, QString&);
QString parseWith(Reader reader, lua_State* L, const char* code, LuaHttpOptions* result = nullptr)
{
    const int top = lua_gettop(L);
    const QByteArray chunk = QByteArray("return ") + code;
    if(luaL_loadstring(L, chunk.constData()) != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK)
    {
        const QString error = "Lua: " + QString::fromUtf8(lua_tostring(L, -1));
        lua_settop(L, top);
        return error;
    }
    lua_pushinteger(L, 42); // something above the options, as a guard
    LuaHttpOptions options;
    QString error;
    const bool ok = reader(L, -2, options, error);
    check(lua_gettop(L) == top + 2 && lua_tointeger(L, -1) == 42, "stack unchanged", __LINE__);
    check(ok == error.isEmpty(), "error text exactly on failure", __LINE__);
    lua_settop(L, top);
    if(result) *result = options;
    return error;
}

QString parse(lua_State* L, const char* code, LuaHttpOptions* result = nullptr)
{ return parseWith(luaHttpOptions, L, code, result); }
QString parseBody(lua_State* L, const char* code, LuaHttpOptions* result = nullptr)
{ return parseWith(luaHttpBody, L, code, result); }
QString parseRequest(lua_State* L, const char* code, LuaHttpOptions* result = nullptr)
{ return parseWith(luaHttpRequestTable, L, code, result); }

// Error of luaHttpPrepare for a URL, "" if it is accepted.
QString urlError(const QByteArray& url)
{
    LuaHttpOptions options;
    options.url = url;
    QNetworkRequest request;
    QString error;
    const bool ok = luaHttpPrepare(options, request, error);
    check(ok == error.isEmpty(), "error text exactly on failure", __LINE__);
    return error;
}

// A server on 127.0.0.1 in its own thread, one request per connection: answer()
// gets the whole request and returns the whole response.
class Server
{
public:
    explicit Server(std::function<QByteArray(const QByteArray&)> answer)
    {
        std::promise<quint16> port;
        std::future<quint16> ready = port.get_future();
        _thread = std::thread([this, answer, &port]() {
            QTcpServer server;
            server.listen(QHostAddress::LocalHost);
            port.set_value(server.serverPort());
            while(!_stop)
            {
                if(!server.waitForNewConnection(20)) continue;
                QTcpSocket* socket = server.nextPendingConnection();
                QByteArray request;
                while(!whole(request) && socket->waitForReadyRead(2000)) request += socket->readAll();
                ++requests;
                socket->write(answer(request));
                socket->waitForBytesWritten(2000);
                socket->disconnectFromHost();
                if(socket->state() != QAbstractSocket::UnconnectedState) socket->waitForDisconnected(2000);
                delete socket;
            }
        });
        _port = ready.get();
    }
    ~Server() { _stop = true; _thread.join(); }
    QByteArray url(const QByteArray& path) const { return "http://127.0.0.1:" + QByteArray::number(_port) + path; }
    std::atomic<int> requests{0};
private:
    static bool whole(const QByteArray& request)
    {
        const int end = request.indexOf("\r\n\r\n");
        if(end < 0) return false;
        const QByteArray head = request.left(end).toLower();
        const int at = head.indexOf("\r\ncontent-length:");
        if(at < 0) return true;
        const int from = at + 17;
        const int to = head.indexOf("\r\n", from);
        return request.size() >= end + 4 + head.mid(from, to < 0 ? -1 : to - from).trimmed().toInt();
    }
    std::atomic<bool> _stop{false};
    quint16 _port = 0;
    std::thread _thread;
};

QByteArray reply(const QByteArray& status, const QByteArray& body, const QByteArray& headers = QByteArray())
{
    return "HTTP/1.1 " + status + "\r\nConnection: close\r\n" + headers +
           "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
}

LuaHttpResponse send(const LuaHttpOptions& options)
{
    QNetworkRequest request;
    LuaHttpResponse response;
    if(!luaHttpPrepare(options, request, response.error, "http")) return response;
    return luaHttpRequest(request, options.method, options.body, 3000, "test");
}

QByteArray header(const LuaHttpResponse& response, const QByteArray& name)
{
    for(const auto& h : response.headers) if(h.first.toLower() == name) return h.second;
    return QByteArray();
}

QByteArray header(const LuaHttpOptions& options, const QByteArray& name)
{
    for(const auto& h : options.headers)
        if(h.first.compare(name, Qt::CaseInsensitive) == 0) return h.second;
    return QByteArray();
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    registerLuaJsonApi(L); // jsonapi.null, jsonapi.array
    LuaHttpOptions o;

    // no options, empty options, no headers
    CHECK(parse(L, "nil", &o).isEmpty() && o.headers.isEmpty() && !o.sameOriginRedirects);
    CHECK(parse(L, "{}", &o).isEmpty() && o.headers.isEmpty());
    CHECK(parse(L, "{headers = {}}", &o).isEmpty() && o.headers.isEmpty());
    {   // nothing given at all (none, not nil)
        const int top = lua_gettop(L);
        QString error;
        LuaHttpOptions none;
        CHECK(luaHttpOptions(L, top + 1, none, error) && none.headers.isEmpty());
    }

    // headers as given; numbers; spaces around the value trimmed
    CHECK(parse(L, "{headers = {['Accept-Language'] = 'de-DE,de;q=0.9', ['User-Agent'] = 'MyBot/1.0', ['X-Count'] = 3, ['X-Ratio'] = 0.5, Accept = '  text/plain\\t'}}", &o).isEmpty());
    CHECK(o.headers.size() == 5);
    CHECK(header(o, "Accept-Language") == "de-DE,de;q=0.9");
    CHECK(header(o, "X-Count") == "3" && header(o, "X-Ratio") == "0.5");
    CHECK(header(o, "Accept") == "text/plain");
    CHECK(o.hasHeader("user-agent") && o.hasHeader("USER-AGENT") && !o.hasHeader("Cookie"));
    CHECK(!o.sameOriginRedirects);
    // UTF-8 and tabs inside the value are fine, an empty value too
    CHECK(parse(L, "{headers = {['X-Name'] = 'Jörg\\tR.', ['X-Empty'] = ''}}", &o).isEmpty() && header(o, "X-Name") == "Jörg\tR.");

    // credentials: redirects only to the same origin
    CHECK(parse(L, "{headers = {Authorization = 'Bearer abc'}}", &o).isEmpty() && o.sameOriginRedirects);
    for(const char* name : {"X-Gotify-Key", "private-token"})
        check(parse(L, (QByteArray("{headers = {['") + name + "'] = 'x'}}").constData(), &o).isEmpty() && o.sameOriginRedirects, name, __LINE__);
    CHECK(parse(L, "{headers = {cookie = 'a=1'}}", &o).isEmpty() && o.sameOriginRedirects);

    // header injection and invalid names
    CHECK(parse(L, "{headers = {['X-A'] = 'a\\r\\nHost: evil'}}").contains("control character"));
    CHECK(parse(L, "{headers = {['X-A'] = 'a\\0b'}}").contains("control character"));
    CHECK(parse(L, "{headers = {['X-A'] = 'a\\127'}}").contains("control character"));
    CHECK(parse(L, "{headers = {['X-A\\r\\nHost'] = 'b'}}") == "invalid header name");
    CHECK(parse(L, "{headers = {['X A'] = 'b'}}") == "invalid header name 'X A'");
    CHECK(parse(L, "{headers = {[':authority'] = 'b'}}").contains("invalid header name"));
    CHECK(parse(L, "{headers = {[''] = 'b'}}").contains("invalid header name"));
    CHECK(parse(L, "{headers = {'positional'}}") == "header names must be strings");

    // headers reserved for Qt, in any spelling
    for(const char* name : {"Host", "content-length", "Transfer-Encoding", "CONNECTION", "Keep-Alive", "Upgrade",
                            "TE", "Trailer", "Expect", "HTTP2-Settings", "Accept-Encoding", "Proxy-Authorization", "proxy-connection"})
    {
        const QByteArray code = QByteArray("{headers = {['") + name + "'] = 'x'}}";
        const QString error = parse(L, code.constData());
        check(error.contains("cannot be set by a script"), name, __LINE__);
    }

    // duplicates differing in case, wrong value types
    CHECK(parse(L, "{headers = {['User-Agent'] = 'a', ['user-agent'] = 'b'}}").contains("given twice"));
    CHECK(parse(L, "{headers = {['X-A'] = true}}").contains("string or number"));
    CHECK(parse(L, "{headers = {['X-A'] = {}}}").contains("string or number"));

    // limits
    CHECK(parse(L, "{headers = {[string.rep('a', 64)] = 'x'}}").isEmpty());
    CHECK(parse(L, "{headers = {[string.rep('a', 65)] = 'x'}}").contains("invalid header name"));
    CHECK(parse(L, "{headers = {['X-A'] = string.rep('a', 4096)}}").isEmpty());
    CHECK(parse(L, "{headers = {['X-A'] = string.rep('a', 4097)}}").contains("longer than 4096"));
    CHECK(parse(L, "(function() local h = {} for i = 1, 32 do h['X-' .. i] = 'v' end return {headers = h} end)()").isEmpty());
    CHECK(parse(L, "(function() local h = {} for i = 1, 33 do h['X-' .. i] = 'v' end return {headers = h} end)()") == "more than 32 headers");

    // the options table itself
    CHECK(parse(L, "'headers'").contains("options table expected"));
    CHECK(parse(L, "{header = {}}").contains("unknown option"));
    CHECK(parse(L, "{headers = {}, timeout = 5}").contains("unknown option"));
    CHECK(parse(L, "{headers = 'Accept: */*'}").contains("headers must be a table"));

    // raw access: metamethods of the tables are not run
    CHECK(parse(L, "setmetatable({}, {__index = function() error('ran') end, __pairs = function() error('ran') end})").isEmpty());
    CHECK(parse(L, "{headers = setmetatable({}, {__index = function() error('ran') end})}", &o).isEmpty() && o.headers.isEmpty());

    // body: a string as it is, a table as JSON
    CHECK(parseBody(L, "'a\\0b \\xff'", &o).isEmpty() && o.body == QByteArray("a\0b \xff", 5) && o.bodyType.startsWith("text/plain"));
    CHECK(parseBody(L, "''", &o).isEmpty() && o.body.isEmpty() && !o.bodyType.isEmpty());
    CHECK(parseBody(L, "{text = 'J\u00f6rg \"x\"', n = 5, list = {1, 2}}", &o).isEmpty());
    CHECK(o.bodyType == "application/json" && o.body == QByteArray("{\"list\":[1,2],\"n\":5,\"text\":\"J\xc3\xb6rg \\\"x\\\"\"}"));
    CHECK(parseBody(L, "{}", &o).isEmpty() && o.body == "{}");
    CHECK(parseBody(L, "{a = jsonapi.null, b = jsonapi.array()}", &o).isEmpty() && o.body == "{\"a\":null,\"b\":[]}");
    CHECK(parseBody(L, "nil").contains("body must be a string"));
    CHECK(parseBody(L, "true").contains("body must be a string"));
    CHECK(parseBody(L, "{f = print}").startsWith("body: "));
    CHECK(parseBody(L, "(function() local t = {} t.t = t return t end)()").contains("nesting"));
    CHECK(parseBody(L, "string.rep('a', 8 * 1024 * 1024)").isEmpty());
    CHECK(parseBody(L, "string.rep('a', 8 * 1024 * 1024 + 1)").contains("longer than 8 MiB"));

    // request table
    CHECK(parseRequest(L, "{url = 'https://a.b/'}", &o).isEmpty() && o.method == "GET" && o.url == "https://a.b/" && o.bodyType.isEmpty());
    CHECK(parseRequest(L, "{url = 'x', method = 'patch', headers = {['X-A'] = 1}, body = {a = 1}}", &o).isEmpty());
    CHECK(o.method == "PATCH" && header(o, "X-A") == "1" && o.body == "{\"a\":1}" && !o.followsRedirects());
    CHECK(parseRequest(L, "{url = 'x', method = 'DELETE'}", &o).isEmpty() && o.bodyType.isEmpty());
    for(const char* method : {"CONNECT", "TRACE", "GET / HTTP/1.1\\r\\nX:", ""})
        CHECK(parseRequest(L, (QByteArray("{url = 'x', method = '") + method + "'}").constData()).contains("method must be"));
    CHECK(parseRequest(L, "{url = 'x', body = 'b'}").contains("have no body"));
    CHECK(parseRequest(L, "{url = 'x', method = 'HEAD', body = ''}").contains("have no body"));
    CHECK(parseRequest(L, "{method = 'GET'}").contains("url is missing"));
    CHECK(parseRequest(L, "{url = 5}").contains("url must be a string"));
    CHECK(parseRequest(L, "{url = 'x', method = true}").contains("method must be a string"));
    CHECK(parseRequest(L, "{url = 'x', timeout = 5}").contains("unknown option (known: url, method, headers, body, secret)"));
    CHECK(parseRequest(L, "{'https://a.b/'}").contains("unknown option"));
    CHECK(parseRequest(L, "{url = 'x', headers = {Host = 'y'}}").contains("cannot be set"));
    CHECK(parseRequest(L, "'https://a.b/'").contains("table expected"));

    // secret: a name, and redirects only to the same origin
    CHECK(parse(L, "{secret = 'ntfy'}", &o).isEmpty() && o.secret == "ntfy" && o.sameOriginRedirects);
    CHECK(parseRequest(L, "{url = 'x', secret = 'ntfy'}", &o).isEmpty() && o.secret == "ntfy" && o.sameOriginRedirects);
    CHECK(parse(L, "{secret = ''}").contains("must not be empty"));
    CHECK(parse(L, "{secret = 5}").contains("secret must be a string"));
    CHECK(parseRequest(L, "{url = 'x', secret = {}}").contains("secret must be a string"));

    {   // where the placeholder counts
        const LuaSecret secret{ "bot", "a.b:443", "123:ABC-def" };
        auto apply = [&secret](const QByteArray& url, const QList<QPair<QByteArray, QByteArray>>& headers, LuaHttpOptions* out = nullptr) {
            LuaHttpOptions options;
            options.url = url;
            options.headers = headers;
            const LuaHttpOptions before = options;
            QString error;
            const bool ok = luaHttpApplySecret(options, secret, error);
            check(ok == error.isEmpty(), "error text exactly on failure", __LINE__);
            check(!error.contains(QString::fromLatin1(secret.value)), "value not in the error", __LINE__);
            check(ok || (options.url == before.url && options.headers == before.headers), "unchanged on failure", __LINE__);
            if(out) *out = options;
            return error;
        };
        const QByteArray p = "{{secret}}";
        for(const char* name : {"Authorization", "AUTHORIZATION", "X-Gotify-Key", "Private-Token", "apikey"})
            check(apply("https://a.b/x", {{name, "Bearer " + p}}, &o).isEmpty() && o.headers[0].second == "Bearer 123:ABC-def" && o.sameOriginRedirects, name, __LINE__);
        for(const char* url : {"https://a.b/bot{{secret}}/send?x=1", "https://a.b/{{secret}}", "https://a.b/{{secret}}?x=1", "https://A.b:443/bot{{secret}}#f"})
            check(apply(url, {}, &o).isEmpty() && o.url == QByteArray(url).replace(p, secret.value), url, __LINE__);
        // other places stay as they are, and do not count
        CHECK(apply("https://a.b/x", {{"Title", p}, {"Authorization", p}}, &o).isEmpty() && header(o, "Title") == p);
        CHECK(apply("https://a.b/x", {{"Title", p}}).contains("is missing"));
        for(const char* url : {"https://a.b/x/{{secret}}", "https://a.b/x?text={{secret}}", "https://a.b?text=/{{secret}}", "https://a.b/#{{secret}}",
                               "https://{{secret}}.a.b/", "https://{{secret}}/", "https://a.b//{{secret}}", "{{secret}}", ""})
            check(apply(url, {}).contains("is missing"), url, __LINE__);
        CHECK(apply("https://a.b/x", {}).contains("is missing"));
        CHECK(apply("https://a.b/{{secret}}{{secret}}", {}).contains("only once"));
        CHECK(apply("https://a.b/{{secret}}", {{"Authorization", p}}).contains("only once"));
        // the host of the secret only
        for(const char* url : {"https://evil.example/", "https://a.b:8443/", "https://a.b.evil.example/", "https://x.a.b/", "https://a.b@evil.example/"})
            check(apply(url, {{"Authorization", p}}).contains("may only be sent to a.b:443"), url, __LINE__);
        CHECK(apply("https://a b/", {{"Authorization", p}}).contains("expects an https:// URL"));
        CHECK(apply("https://a.b/", {{"Authorization", QByteArray(4090, 'x') + p}}).contains("longer than 4096"));
        // a value that would change the URL
        const LuaSecret slash{ "s", "a.b:443", "abc/../def?x" };
        LuaHttpOptions options;
        QString error;
        options.url = "https://a.b/{{secret}}";
        CHECK(!luaHttpApplySecret(options, slash, error) && error.contains("not allowed in a URL"));
    }

    {   // secrets on the wire
        QByteArray seen;
        Server target([](const QByteArray&) { return reply("200 OK", "target"); });
        Server server([&](const QByteArray& request) {
            seen = request;
            if(request.contains("/moved")) return reply("302 Found", "", "Location: " + target.url("/t") + "\r\n");
            return reply("200 OK", "got tok-12345678.", "X-Echo: tok-12345678\r\n");
        });
        const LuaSecret secret{ "svc", LuaSecrets::hostOf(QUrl(server.url("/"))), "tok-12345678" };
        LuaHttpOptions options;
        QString error;
        options.method = "POST";
        options.url = server.url("/bot{{secret}}/send?text=%7B%7Bsecret%7D%7D");
        options.body = "text {{secret}}";
        options.bodyType = "text/plain";
        CHECK(luaHttpApplySecret(options, secret, error));
        LuaHttpResponse r = send(options);
        CHECK(seen.startsWith("POST /bottok-12345678/send?text=%7B%7Bsecret%7D%7D HTTP/1.1\r\n") && seen.endsWith("\r\n\r\ntext {{secret}}"));
        luaHttpRedact(r, secret);
        CHECK(r.body == "got [secret:svc]." && header(r, "x-echo") == "[secret:svc]");
        r.error = "could not open https://a.b/tok-12345678/";
        luaHttpRedact(r, secret);
        CHECK(r.error == "could not open https://a.b/[secret:svc]/");

        const LuaSecret odd{ "odd", "a.b:443", "ab/c\"d+e\\f=" };
        r.body = "ab/c\"d+e\\f= | ab/c\\\"d+e\\\\f= | ab\\/c\\\"d+e\\\\f= | ab%2Fc%22d%2Be%5Cf%3D";
        luaHttpRedact(r, odd);
        CHECK(r.body == "[secret:odd] | [secret:odd] | [secret:odd] | [secret:odd]");

        LuaHttpOptions moved; // never on to another host, whatever the header
        moved.url = server.url("/moved");
        moved.headers.append(qMakePair(QByteArray("X-Gotify-Key"), QByteArray("{{secret}}")));
        CHECK(luaHttpApplySecret(moved, secret, error));
        r = send(moved);
        CHECK(seen.toLower().contains("x-gotify-key: tok-12345678\r\n") && !r.error.isEmpty() && target.requests == 0);
    }

    // URLs: https only
    CHECK(urlError("https://example.org/a?b=c").isEmpty());
    for(const char* url : {"http://example.org/", "http://127.0.0.1:9092/", "file:///etc/passwd", "https://user:pw@example.org/",
                           "https://", "example.org", "", "https://exa mple.org/"})
        check(urlError(url).contains("expects an https:// URL"), url, __LINE__);

    {   // what arrives at the server; every status is a complete answer
        QByteArray seen;
        Server server([&seen](const QByteArray& request) {
            seen = request;
            if(request.startsWith("POST /bad")) return reply("400 Bad Request", "{\"description\":\"why\"}", "X-Reason: because\r\n");
            if(request.startsWith("POST /auth")) return reply("401 Unauthorized", "no", "WWW-Authenticate: Basic realm=\"x\"\r\n");
            if(request.startsWith("DELETE")) return QByteArray("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
            if(request.startsWith("HEAD")) return QByteArray("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 1000\r\n\r\n");
            if(request.startsWith("GET /short")) return QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\nshort");
            if(request.startsWith("GET /broken")) return QByteArray("HTTP/1.1 500 Oops\r\nContent-Length: 1000\r\n\r\nshort");
            return reply("200 OK", "fine");
        });
        for(const char* method : {"POST", "PUT", "PATCH"})
        {
            LuaHttpOptions options;
            options.method = method;
            options.url = server.url("/x?y=1");
            options.body = "{\"a\":1}";
            options.bodyType = "application/json";
            options.headers.append(qMakePair(QByteArray("Authorization"), QByteArray("Bearer t")));
            const LuaHttpResponse r = send(options);
            check(r.error.isEmpty() && r.complete && r.status == 200 && r.body == "fine", method, __LINE__);
            check(seen.startsWith(QByteArray(method) + " /x?y=1 HTTP/1.1\r\n") && seen.endsWith("\r\n\r\n{\"a\":1}"), method, __LINE__);
            check(seen.toLower().contains("content-type: application/json\r\n"), method, __LINE__);
            check(seen.toLower().contains("authorization: bearer t\r\n"), method, __LINE__);
            options.headers.append(qMakePair(QByteArray("content-type"), QByteArray("text/csv"))); // the script's own type wins
            send(options);
            check(seen.toLower().contains("content-type: text/csv\r\n") && !seen.contains("application/json"), method, __LINE__);
        }
        LuaHttpOptions options;
        options.method = "POST";
        options.url = server.url("/bad");
        LuaHttpResponse r = send(options);
        CHECK(r.complete && r.status == 400 && r.body == "{\"description\":\"why\"}" && r.error.contains("HTTP 400"));
        CHECK(header(r, "x-reason") == "because");
        options.url = server.url("/auth");
        r = send(options);
        CHECK(r.complete && r.status == 401 && r.body == "no");
        options.method = "DELETE";
        r = send(options);
        CHECK(r.complete && r.error.isEmpty() && r.status == 204 && r.body.isEmpty());
        options.method = "HEAD";
        r = send(options);
        CHECK(r.complete && r.error.isEmpty() && r.status == 200 && r.body.isEmpty());
        CHECK(seen.startsWith("HEAD /auth"));
        options.method = "GET";
        options.url = server.url("/short"); // cut off: not complete
        r = send(options);
        CHECK(!r.complete && !r.error.isEmpty());
        options.url = server.url("/broken");
        r = send(options);
        CHECK(!r.complete && !r.error.isEmpty());
    }
    {   // redirects: a body never goes on to another place, GET follows
        Server target([](const QByteArray&) { return reply("200 OK", "target"); });
        const QByteArray location = "Location: " + target.url("/t") + "\r\n";
        Server server([&location](const QByteArray& request) {
            return reply(request.contains("/307") ? "307 Temporary Redirect" : "302 Found", "moved", location);
        });
        for(const char* method : {"POST", "PUT", "PATCH", "DELETE"})
            for(const char* path : {"/302", "/307"})
            {
                LuaHttpOptions options;
                options.method = method;
                options.url = server.url(path);
                options.body = "private";
                options.bodyType = "text/plain";
                const LuaHttpResponse r = send(options);
                check(r.complete && r.status / 100 == 3 && !r.error.isEmpty() && header(r, "location") == target.url("/t"), method, __LINE__);
            }
        CHECK(target.requests == 0);
        LuaHttpOptions options;
        options.url = server.url("/302");
        LuaHttpResponse r = send(options);
        CHECK(r.complete && r.status == 200 && r.body == "target" && target.requests == 1);
        options.sameOriginRedirects = true; // credentials among the headers
        r = send(options);
        CHECK(!r.complete && !r.error.isEmpty() && target.requests == 1);
    }
    {   // nobody listens
        QByteArray url;
        { Server gone([](const QByteArray&) { return QByteArray(); }); url = gone.url("/"); }
        LuaHttpOptions options;
        options.url = url;
        const LuaHttpResponse r = send(options);
        CHECK(!r.complete && r.status == 0 && r.error.contains("connection failed"));
    }

    lua_close(L);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
