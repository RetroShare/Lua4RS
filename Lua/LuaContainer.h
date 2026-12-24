#ifndef LUACONTAINER_H
#define LUACONTAINER_H

#include <QDateTime>
#include <QList>
#include <QSettings>
#include <QString>
#include <QTime>

#include "LuaEvent.h"

// When a script runs automatically. Plain settings, no run state: replacing
// them (GUI save, MCP set_triggers) keeps the timer's schedule.
struct LuaTriggers
{
    bool every = false;
    uint everyAmount = 5;
    uint everyUnit = 1;     // 0 seconds, 1 minutes, 2 hours, 3 days, 4 weeks
    bool once = false;
    QDateTime onceAt;
    bool startup = false;
    bool shutdown = false;
    QList<uint> eventIds;   // also ids that are no longer in the event catalog

    bool window = false;    // only run between windowFrom and windowTo
    QTime windowFrom = QTime(0, 0);
    QTime windowTo = QTime(0, 0);

    // "once" still runs this late (worker busy, RetroShare restarted shortly
    // after the due time); later it is skipped.
    static constexpr int kOnceLateSeconds = 15 * 60;

    static constexpr const char* kUnitNames[5] = { "seconds", "minutes", "hours", "days", "weeks" }; // everyUnit
    static constexpr uint kMaxAmount = 100000;   // everyAmount in the editor
    static constexpr uint kMinAgentSeconds = 10; // shortest interval an agent can set or suggest

    // seconds of the repeat interval; 0 if invalid (unit or overflow)
    static quint64 intervalSeconds(uint amount, uint unit);
};

class LuaContainer
{
public:
    QString getName() const { return _name; }
    void setName(const QString& name); // adds ".lua" if missing
    QString getCode() const { return _code; }
    void setCode(const QString& code) { _code = code; }
    QString getDesc() const { return _description; }
    void setDesc(const QString& desc) { _description = desc; }

    bool getEnabled() const { return _enabled; }
    void setEnabled(bool enable) { _enabled = enable; }

    const LuaTriggers& triggers() const { return _triggers; }
    // Keeps the run state; a timer that is switched off starts anew.
    void setTriggers(const LuaTriggers& triggers);
    // e.g. "Event|Startup|TimerInterval", for tooltips
    QString getTriggerNames() const;

    // Whether the event starts the script; remembers the run if so.
    // kind: for timer ticks "timer" or "once", else unchanged.
    bool isTriggered(const LuaEvent& event, const char** kind = nullptr);
    // A run not started by a trigger (rs.runLater) counts as last run too.
    void noteRun(const QDateTime& at) { _lastRun = at; }

    // Last automatic run (any trigger); invalid if the script never ran.
    QDateTime getLastRun() const { return _lastRun; }
    // Last run of the repeat timer, its schedule; invalid if it never ran.
    QDateTime getTimerLastRun() const { return _triggers.every ? _timerLastRun : QDateTime(); }

    // The .ini next to the script (format of earlier Lua4RS versions).
    void toSettings(QSettings& settings);
    void fromSettings(QSettings& settings);

private:
    QString _name;
    QString _code;
    QString _description;
    bool _enabled = false;
    LuaTriggers _triggers;

    QDateTime _lastRun;
    QDateTime _timerLastRun;
    QDateTime _onceLastRun; // only other triggers' runs must not count for once
};

#endif // LUACONTAINER_H
