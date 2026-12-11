// Tests for the options of http.get (headers), no RetroShare or network needed.
// Build: qmake http.pro && make && ./tst_http
#include <cstdio>

#include <lua.hpp>

#include "LuaHttpOptions.h"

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
QString parse(lua_State* L, const char* code, LuaHttpOptions* result = nullptr)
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
    const bool ok = luaHttpOptions(L, -2, options, error);
    check(lua_gettop(L) == top + 2 && lua_tointeger(L, -1) == 42, "stack unchanged", __LINE__);
    check(ok == error.isEmpty(), "error text exactly on failure", __LINE__);
    lua_settop(L, top);
    if(result) *result = options;
    return error;
}

QByteArray header(const LuaHttpOptions& options, const QByteArray& name)
{
    for(const auto& h : options.headers)
        if(h.first.compare(name, Qt::CaseInsensitive) == 0) return h.second;
    return QByteArray();
}
} // namespace

int main()
{
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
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

    // headers http.get sets itself, in any spelling
    for(const char* name : {"Host", "content-length", "Transfer-Encoding", "CONNECTION", "Keep-Alive", "Upgrade",
                            "TE", "Trailer", "Expect", "HTTP2-Settings", "Accept-Encoding", "Proxy-Authorization", "proxy-connection"})
    {
        const QByteArray code = QByteArray("{headers = {['") + name + "'] = 'x'}}";
        const QString error = parse(L, code.constData());
        check(error.contains("is set by http.get itself"), name, __LINE__);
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

    lua_close(L);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
