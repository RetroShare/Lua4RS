#pragma once

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QUrl>

// A token for http.*, bound to the one host it may be sent to. Only the code
// that sends the request gets the value: never Lua, the GUI or MCP.
struct LuaSecret
{
    QString name;
    QString host;     // see LuaSecrets::hostOf
    QByteArray value;
};

// The user's secrets, persisted by p3Lua4RS in RetroShare's signed and
// encrypted config. Set in the GUI only: an approval covers the code of a
// script, not the account its secret belongs to, so an agent must not be able
// to exchange one. Independent of RetroShare headers.
class LuaSecrets
{
public:
    static const int kMaxName = 64;
    static const int kMinValue = 8;    // shorter ones would be cut out of ordinary answers
    static const int kMaxValue = 4000;
    // All together must fit into one config item: RetroShare saves larger ones
    // (over 262143 bytes), but drops them when it loads them.
    static const int kMaxSecrets = 30;

    struct Info // what may be shown
    {
        QString name;
        QString host;  // without the default port 443
        QDateTime setAt; // UTC
    };
    std::vector<Info> list() const; // by name

    enum class Error { None, Name, Host, Value, TooMany };
    // Creates or replaces a secret. host: "ntfy.sh", "host:8443", or the https URL.
    Error set(const QString& name, const QString& host, const QString& value);
    bool remove(const QString& name);
    bool contains(const QString& name) const;

    bool find(const QString& name, LuaSecret& secret) const; // for sending only

    void setChangedCallback(std::function<void()> callback);

    std::vector<std::pair<std::string, std::string>> toKeyValues() const;
    bool fromKeyValue(const std::string& key, const std::string& value); // false: not ours

    static bool validName(const QString& name);
    // "host:port" in one fixed spelling (lower case, punycode), to compare.
    // No port means 443, not any port. Empty without a host.
    static QString hostOf(const QUrl& url);
    // The same for what the user types; empty if it is not just a host.
    static QString parseHost(const QString& text);

private:
    struct Entry { QString host; QByteArray value; QDateTime setAt; };
    void notifyChanged() const;

    mutable std::mutex _mutex;
    std::map<QString, Entry> _entries;
    std::function<void()> _changed;
};
