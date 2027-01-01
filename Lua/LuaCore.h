#ifndef LUACORE_H
#define LUACORE_H

#include <iostream>
#include <string.h>
#include <map>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <chrono>

#include <QObject>
#include <QStringList>

#include <util/rsthreads.h> // for RsMutex

#include "LuaBindings.h"
#include "LuaCanvas.h"
#include "LuaEvent.h"
#include "LuaLater.h"
#include "LuaNotifications.h"
#include "LuaRun.h"
#include "LuaSandbox.h"
#include "LuaStore.h"
#include "LuaTrust.h"
#include "LuaTrustStore.h"
#include "mcp/McpSettings.h"
#include "LuaSecrets.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

// The sandbox relies on _ENV; 5.1/LuaJIT/5.2/5.3 are not supported.
#if LUA_VERSION_NUM != 504 && LUA_VERSION_NUM != 505
#error "Lua4RS requires Lua 5.4 or 5.5"
#endif

typedef std::map<std::string, std::string>  parameterMap;


class Lua4RSWidget;
class Lua4RSNotify;
class Lua4RSTickThread;
class LuaList;
class LuaContainer;

class LuaCore : public QObject
{
    Q_OBJECT

public:
    LuaCore();
    ~LuaCore();

    void shutDown();
    void requestStop();
    // name: script the editor shows (env of sandboxed runs), trust: see
    // LuaTrustStore::forEditor
    bool queueManualRun(const QString& code, const QString& name, LuaTrust trust);
    // Run for the MCP agent, after the current run. Returns nullptr if the
    // queue is full or Lua is not ready. See LuaAgentRun for abandoning.
    std::shared_ptr<LuaAgentRun> queueAgentRun(const QString& name, const QString& code,
                                               LuaTrust trust, const QJsonObject* args, bool adHoc,
                                               const QString& trigger);
    // Plugin log for get_logs: entries with id > since, optionally of one script,
    // at most limit (newest last).
    std::vector<LuaLogEntry> logEntries(quint64 since, const QString& script, int limit) const;
    // Protect script containers and triggers, never hold this while executing Lua.
    std::recursive_mutex& scriptsMutex() { return _scriptsMutex; }

    // All native bindings (registered at startup), for the GUI and MCP.
    const std::vector<LuaBinding>& bindings() const;

    void processEvent(LuaEvent *e);
    void processEvent(LuaEventList &lel);
    bool processEventQueue();

    // invoke lua
    bool runLuaByString(const QString& code, const QString& name, LuaTrust trust);
    bool configureJsonApi(const QString& url, const QString& username,
                          const QString& password, QString& error);
    void runLuaByName(const QString& name);
    void runLuaByEvent(const QString& name, const QString& code, const LuaEvent& event, const QString& trigger);

    // Trust a stored script runs with (approval + hash rule, see LuaTrustStore).
    LuaTrust trustForScript(const QString& name, const QString& code) const;
    LuaTrustStore& trustStore() { return _trust; }
    McpSettings& mcpSettings() { return _mcpSettings; }
    LuaStore& store() { return _store; }
    LuaSecrets& secrets() { return _secrets; }
    // Runs scripts planned for themselves with rs.runLater.
    const LuaLater& later() const { return _later; }
    // Toasters of rs.notify and of failed automatic runs.
    LuaNotifications& notifications() { return _notifications; }
    // Lua worker, during a run: rs.notify. False and why if not shown.
    bool notifyFromScript(const QString& title, const QString& text, const char*& why);
    // Lua worker: name of the script that runs now ("" between runs).
    QString currentScript() const;
    // Any thread: drop the planned run of a script (also what a running run
    // of it would plan), with a log line saying why. Returns whether one was planned.
    bool cancelRunLater(const QString& name, const QString& reason);
    int cancelAllRunLater();
    // Forget the sandbox globals of a script that was renamed or deleted, so a
    // later script of that name starts clean. Applied by the worker before and
    // after the next run (never blocks on a running script).
    void forgetScriptState(const QString& name);
    // Full names (e.g. "chat.sendChat") of all bindings tagged write / sensitive.
    const QStringList& writeFunctions() const { return _writeFunctions; }
    const QStringList& sensitiveFunctions() const { return _sensitiveFunctions; }

    // getter & setter
    void setUi(Lua4RSWidget* ui);
    Lua4RSNotify *notify() const;
    LuaList* codeList() const;
    std::string getPath() const;

    // signals
    void emitAppendOutput(const QString& s);
    void emitClearOutput();

private:
    void applyForgottenStatesLocked(); // with _mutexRunLua held
    // args: event data, simulated data (jsonArgs) or nil
    // trigger: why the script runs, the Lua variable `trigger` (timer, once,
    // startup, shutdown, later, manual, agent, test or the event name)
    bool executeLocked(const QString& name, const QString& code, LuaTrust trust, const LuaEvent* event,
                       const QString& trigger, const QJsonObject* jsonArgs = nullptr);
    void runPlanned(const QString& name, const LuaLater::Planned& planned);
    // "running <name> [level] — trigger: <trigger>"
    void logRunStart(const QString& name, const QString& code, const QString& trigger);
    void finishRunLater(const QString& name, bool ok);
    void runAgent(LuaAgentRun& run);
    // Log line for the GUI and get_logs (kind: info, error, output).
    // script: owner of the line, default: the script running now
    void logLine(const QString& kind, const QString& text, const QString& script = QString());
    void logInfo(const QString& text) { logLine("info", text); }
    void recordLog(const QString& kind, const QString& text, const QString& script = QString());
    void dispatchEvent(const LuaEvent& event);
    // Pops and logs the error of a failed run; returns its text ("" if ok).
    QString reportLuaErrors(lua_State *L, int status, LuaTrust trust);
    // Toaster when an automatic run fails after one that did not.
    void noteRunResult(const QString& name, const QString& trigger, const QString& error);
    void registerBindings();

    const std::string _folderName;
    std::string _path;

    LuaSandbox::MemoryLimiter _memory;
    lua_State* L;

    RsMutex _mutex;
    RsMutex _mutexRunLua;

    LuaList* _luaList;
    Lua4RSNotify* _notify;
    Lua4RSWidget* _ui;

    std::recursive_mutex _scriptsMutex;
    LuaTrustStore _trust;
    LuaStore _store;
    LuaCanvas _canvas; // Lua worker only, under _mutexRunLua
    LuaLater _later;
    bool _eventsTurn = false; // after a planned run, a waiting event goes first (under _mutex)
    LuaNotifications _notifications;
    std::map<QString, bool> _lastRunFailed; // Lua worker only, automatic runs
    LuaStore::Mode _storeMode = LuaStore::Mode::Normal; // next run, Lua worker only
    McpSettings _mcpSettings;
    LuaSecrets _secrets;
    QStringList _writeFunctions;
    QStringList _sensitiveFunctions;
    std::mutex _forgetMutex;
    std::vector<std::string> _forget; // script names, see forgetScriptState
    QString _manualCode;
    QString _manualName;
    LuaTrust _manualTrust = LuaTrust::SandboxReadOnly;
    bool _manualPending = false;
    std::atomic<bool> _ready{false};
    std::atomic<bool> _cancel{false};
    size_t _outputRemaining = 0;
    unsigned _outputMessages = 0;
    std::chrono::steady_clock::time_point _outputWindow;
    LuaEventQueue _events;
    std::deque<std::shared_ptr<LuaAgentRun>> _agentRuns; // under _mutex

    // Only touched by the Lua worker during a run (under _mutexRunLua).
    LuaRunResult* _capture = nullptr;
    int _captureBytes = 0;

    mutable std::mutex _logMutex;
    std::deque<LuaLogEntry> _log;
    quint64 _logNextId = 1;
    QString _runningScript; // under _logMutex
    // disable trigger on shutdown
    std::atomic<bool> _shutDownImminent{false};

signals:
    void manualRunFinished(bool success);
    void appendLog(const QString& s);
    void appendOutput(const QString& s);
    // GUI thread, for changes made by the MCP agent: before a script is
    // deleted (drop pointers to it) and after scripts changed.
    void scriptAboutToBeRemoved(const QString& name);
    void scriptChangedExternally(const QString& name);
    // Worker thread: a trigger fired and the script is about to run.
    void scriptTriggered(const QString& name);
    // Worker thread: a run of a script that used canvas.* ended without error
    // (not for test runs with simulated args or ad-hoc agent code).
    void canvasChanged(const QString& name, const LuaDrawing& drawing);
    // Any thread: a run was planned, cancelled or started (rs.runLater).
    void runLaterChanged();
    void clearOutput();
};

#endif // LUACORE_H
