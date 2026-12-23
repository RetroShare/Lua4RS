#ifndef LUA_LATER_H
#define LUA_LATER_H

#include <chrono>
#include <map>
#include <mutex>
#include <optional>

#include <QDateTime>
#include <QString>

struct lua_State;

// rs.runLater(seconds): a script plans one later run of itself (retry,
// measurement series started by hand, long work in chunks).
//
// - At most one planned run per script; a new call replaces it, nil cancels.
//   The call returns the seconds left of the run it replaced, or nil.
// - Takes effect only when the run ends without error (like canvas): a failing
//   chain stops, a failing event run leaves another chain alone.
// - Only from runs on the real store (no test or ad-hoc runs) and only if the
//   code that ran is the saved code; the planned run executes that code and is
//   dropped if the script changed in between.
// - Scripts that are not approved (everything the agent writes) wait at least
//   kMinSecondsUnapproved, like the agent's timers; shorter requests are raised.
// - Counted from the end of the run. Due when the wall clock or the monotonic
//   clock says so: catches up after standby, not delayed by a clock set back.
// - Not kept across restarts. State lives in the store, not in the call.
class LuaLater
{
public:
    static constexpr double kMinSeconds = 1;
    static constexpr double kMaxSeconds = 24 * 60 * 60;
    static constexpr double kMinSecondsUnapproved = 10;

    using SteadyTime = std::chrono::steady_clock::time_point;

    struct Planned
    {
        QDateTime due;           // UTC
        SteadyTime steadyDue;
        QString code;            // the saved code when it was planned
    };

    // What the end of a run did, for the log.
    enum class Outcome
    {
        None,             // runLater not called
        Planned,          // seconds()
        Cancelled,        // runLater(nil)
        NotAllowed,       // test, ad-hoc or shutdown run
        FailedRun,        // the run ended with an error
        NotSaved,         // the code that ran differs from the saved code
        CancelledMeanwhile// the user cancelled while the script ran
    };

    // Lua worker, around one run. allowed: real run (store mode Normal, not
    // shutting down).
    void begin(const QString& script, const QString& code, bool allowed);
    // Whether the running script called runLater (then end() needs the saved code).
    bool wasCalled() const;
    // savedCode: the script's saved code now (null if it no longer exists).
    // minSeconds: shorter requests are raised to it (kMinSecondsUnapproved).
    Outcome end(bool ok, const QString& savedCode, bool scriptExists, double minSeconds = kMinSeconds);
    // Seconds until the run planned by the run that just ended.
    double lastSeconds() const { return _requestSeconds; }
    // Whether end() raised the request to minSeconds.
    bool lastRaised() const { return _raised; }

    // Lua: rs.runLater(seconds | nil)
    static void install(lua_State* L, LuaLater* later);
    static int luaRunLater(lua_State* L);

    // Lua worker: the next due run, removed from the plan.
    std::optional<std::pair<QString, Planned>> takeDue(const QDateTime& nowUtc, SteadyTime nowSteady);
    std::optional<std::pair<QString, Planned>> takeDue()
    { return takeDue(QDateTime::currentDateTimeUtc(), std::chrono::steady_clock::now()); }

    // Any thread. cancel also drops what a running run of the script plans.
    bool cancel(const QString& name);
    int cancelAll();
    std::map<QString, QDateTime> planned() const; // name -> due (UTC)
    bool isPlanned(const QString& name) const;

private:
    static LuaLater* from(lua_State* L);

    mutable std::mutex _mutex;
    std::map<QString, Planned> _planned;
    std::map<QString, quint64> _generation; // bumped by cancel

    // current run (Lua worker)
    QString _script;
    QString _code;
    bool _active = false;
    bool _allowed = false;
    quint64 _startGeneration = 0;
    bool _called = false;
    bool _requested = false;     // false: cancel
    double _requestSeconds = 0;
    bool _raised = false;
};

#endif // LUA_LATER_H
