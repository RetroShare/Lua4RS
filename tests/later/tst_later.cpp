// Tests for rs.runLater (LuaLater), no RetroShare needed.
// Build: qmake later.pro && make && ./tst_later
#include <cstdio>

#include <lua.hpp>

#include "LuaLater.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

lua_State* newState(LuaLater& later)
{
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    LuaLater::install(L, &later);
    lua_pushcfunction(L, LuaLater::luaRunLater);
    lua_setglobal(L, "runLater");
    return L;
}

struct Run
{
    LuaLater::Outcome outcome = LuaLater::Outcome::None;
    QString error;   // Lua error of the code, if any
    QString result;  // what the code returned (tostring)
};

// One run of `script` whose saved code is `saved`; `code` is what runs.
Run run(lua_State* L, LuaLater& later, const QString& script, const char* code,
        bool allowed = true, const QString& saved = QString(), bool fail = false)
{
    Run r;
    const QString ran = QString::fromUtf8(code);
    later.begin(script, ran, allowed);
    if(luaL_loadstring(L, code) != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK)
        r.error = QString::fromUtf8(lua_tostring(L, -1));
    else r.result = QString::fromUtf8(luaL_tolstring(L, -1, nullptr)), lua_pop(L, 1);
    lua_pop(L, 1);
    r.outcome = later.end(r.error.isEmpty() && !fail, saved.isNull() ? ran : saved, true);
    return r;
}

const auto now = [] { return QDateTime::currentDateTimeUtc(); };
const auto steadyNow = [] { return std::chrono::steady_clock::now(); };
} // namespace

int main()
{
    using O = LuaLater::Outcome;
    LuaLater later;
    lua_State* L = newState(later);

    // Not called: nothing changes.
    CHECK(run(L, later, "a.lua", "return 1").outcome == O::None);
    CHECK(later.planned().empty());

    // Plan, see it, replace it (returns the seconds left), cancel it.
    {
        Run r = run(L, later, "a.lua", "return tostring(runLater(30))");
        CHECK(r.outcome == O::Planned);
        CHECK(r.result == "nil");
        CHECK(later.isPlanned("a.lua"));
        const qint64 left = now().secsTo(later.planned().at("a.lua"));
        CHECK(left >= 29 && left <= 30);

        r = run(L, later, "a.lua", "local a = runLater(5); local b = runLater(nil); return a .. ',' .. tostring(b)");
        CHECK(r.outcome == O::Cancelled);
        CHECK(r.result == "30,5");
        CHECK(!later.isPlanned("a.lua"));
        CHECK(later.lastSeconds() == 0);
    }

    // Only a run that ends without error plans.
    {
        CHECK(run(L, later, "a.lua", "runLater(10)").outcome == O::Planned);
        const QDateTime due = later.planned().at("a.lua");
        Run r = run(L, later, "a.lua", "runLater(1000) error('boom')");
        CHECK(r.outcome == O::FailedRun);
        CHECK(later.planned().at("a.lua") == due);
        r = run(L, later, "a.lua", "runLater(nil)", true, QString(), true); // ended with an error
        CHECK(r.outcome == O::FailedRun);
        CHECK(later.isPlanned("a.lua"));
    }

    // Test/ad-hoc runs: the call answers as in a real run, but is dropped.
    {
        Run r = run(L, later, "a.lua", "return tostring(runLater(nil))", false);
        CHECK(r.outcome == O::NotAllowed);
        CHECK(r.result == "10");
        CHECK(later.isPlanned("a.lua"));
    }

    // Code that is not the saved code does not plan (but may cancel).
    {
        CHECK(run(L, later, "b.lua", "runLater(10)", true, "other code").outcome == O::NotSaved);
        CHECK(!later.isPlanned("b.lua"));
        later.begin("b.lua", "runLater(10)", true);
        luaL_dostring(L, "runLater(10)");
        CHECK(later.end(true, QString(), false) == O::NotSaved); // script deleted meanwhile
        CHECK(!later.isPlanned("b.lua"));
    }

    // Cancelled while the script runs: what the run plans is dropped too.
    {
        later.begin("a.lua", "runLater(10)", true);
        luaL_dostring(L, "runLater(10)");
        CHECK(later.cancel("a.lua"));
        CHECK(later.end(true, "runLater(10)", true) == O::CancelledMeanwhile);
        CHECK(!later.isPlanned("a.lua"));
        // The next run plans again.
        CHECK(run(L, later, "a.lua", "runLater(10)").outcome == O::Planned);
        later.begin("a.lua", "runLater(10)", true);
        luaL_dostring(L, "runLater(10)");
        CHECK(later.cancelAll() == 1);
        CHECK(later.end(true, "runLater(10)", true) == O::CancelledMeanwhile);
        CHECK(later.planned().empty());
    }

    // Arguments.
    {
        CHECK(!run(L, later, "c.lua", "runLater(0.5)").error.isEmpty());
        CHECK(!run(L, later, "c.lua", "runLater(86401)").error.isEmpty());
        CHECK(!run(L, later, "c.lua", "runLater(0/0)").error.isEmpty());
        CHECK(!run(L, later, "c.lua", "runLater('soon')").error.isEmpty());
        CHECK(run(L, later, "c.lua", "runLater('10')").outcome == O::Planned); // Lua converts numeric strings
        CHECK(run(L, later, "c.lua", "runLater()").outcome == O::Cancelled);
        CHECK(run(L, later, "c.lua", "runLater(86400)").outcome == O::Planned);
        CHECK(run(L, later, "c.lua", "runLater(1.5)").outcome == O::Planned);
        CHECK(later.lastSeconds() == 1.5);
        CHECK(!later.lastRaised());
        later.cancel("c.lua");
    }

    // Scripts that are not approved wait at least kMinSecondsUnapproved.
    {
        const char* code = "runLater(2)";
        later.begin("u.lua", code, true);
        CHECK(luaL_dostring(L, code) == LUA_OK);
        CHECK(later.end(true, code, true, LuaLater::kMinSecondsUnapproved) == O::Planned);
        CHECK(later.lastSeconds() == LuaLater::kMinSecondsUnapproved);
        CHECK(later.lastRaised());
        const qint64 left = now().secsTo(later.planned().at("u.lua"));
        CHECK(left >= 9 && left <= 10);
        const char* longer = "runLater(30)";
        later.begin("u.lua", longer, true);
        CHECK(luaL_dostring(L, longer) == LUA_OK);
        CHECK(later.end(true, longer, true, LuaLater::kMinSecondsUnapproved) == O::Planned);
        CHECK(later.lastSeconds() == 30);
        CHECK(!later.lastRaised());
        later.cancel("u.lua");
        // Outside a run (e.g. a coroutine kept until later) it is an error.
        CHECK(luaL_dostring(L, "runLater(10)") != LUA_OK);
        lua_pop(L, 1);
    }

    // Due by the wall clock (after standby) or the monotonic clock (clock set
    // back), the earliest first, and only once.
    {
        later.cancelAll();
        CHECK(run(L, later, "x.lua", "runLater(100)").outcome == O::Planned);
        CHECK(run(L, later, "y.lua", "runLater(50)").outcome == O::Planned);
        CHECK(!later.takeDue(now(), steadyNow()));
        // wall clock 60 s ahead: only y
        auto due = later.takeDue(now().addSecs(60), steadyNow());
        CHECK(due && due->first == "y.lua" && due->second.code == "runLater(50)");
        CHECK(!later.takeDue(now().addSecs(60), steadyNow()));
        // clock set back an hour, but 120 s passed on the monotonic clock: x
        due = later.takeDue(now().addSecs(-3600), steadyNow() + std::chrono::seconds(120));
        CHECK(due && due->first == "x.lua");
        CHECK(later.planned().empty());
        // both due: earliest first
        run(L, later, "x.lua", "runLater(20)");
        run(L, later, "y.lua", "runLater(10)");
        due = later.takeDue(now().addSecs(30), steadyNow());
        CHECK(due && due->first == "y.lua");
        due = later.takeDue(now().addSecs(30), steadyNow());
        CHECK(due && due->first == "x.lua");
    }

    // A run started by its plan does not see itself as planned anymore.
    {
        run(L, later, "z.lua", "runLater(5)");
        auto due = later.takeDue(now().addSecs(10), steadyNow());
        CHECK(due.has_value());
        Run r = run(L, later, "z.lua", "return tostring(runLater(5))");
        CHECK(r.result == "nil" && r.outcome == O::Planned);
    }

    lua_close(L);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
