#pragma once

#include <QByteArray>
#include <QString>

struct lua_State;
class QJsonValue;
class QNetworkProxy;
class QNetworkRequest;

// Independent of RetroShare headers and libraries; also used by the CLI runner.
void registerLuaJsonApi(lua_State* state, bool standalone = false);

// Pushes a JSON value as Lua value (as jsonapi.decode does). Returns false and
// pushes nothing if it is nested too deeply or has inexact numbers.
bool pushLuaJson(lua_State* state, const QJsonValue& value, QString& error);

// Converts the Lua value at index to JSON (as jsonapi.encode does).
bool luaToJson(lua_State* state, int index, QJsonValue& value, QString& error);

struct LuaHttpResponse
{
    QByteArray body;
    int status = 0;  // 0: no HTTP response
    QString error;   // empty only for a complete 2xx response
};

// Blocking request for bindings: POST with a body, else GET. Ends with the running
// script's time limit or cancellation; at most 8 MiB. label starts error messages.
// Each call has its own connection and cookies, unless perRun is set: then all
// requests of the running script share them until the run ends (faster: one TLS
// handshake per host instead of one per request).
LuaHttpResponse luaHttpRequest(const QNetworkRequest& request, const QByteArray* post, int timeoutMs,
                               const QString& label, const QNetworkProxy* proxy = nullptr,
                               bool perRun = false);
