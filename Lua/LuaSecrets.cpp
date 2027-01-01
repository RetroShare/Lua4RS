#include "LuaSecrets.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace {
const std::string kPrefix = "L4R_SECRET:";

// Printable ASCII without spaces: fits into a header as it is.
bool validValue(const QString& value)
{
    if(value.size() < LuaSecrets::kMinValue || value.size() > LuaSecrets::kMaxValue) return false;
    for(const QChar c : value)
        if(c.unicode() < 0x21 || c.unicode() > 0x7e) return false;
    return true;
}
}

bool LuaSecrets::validName(const QString& name)
{
    if(name.isEmpty() || name.size() > kMaxName) return false;
    for(const QChar c : name)
    {
        const ushort u = c.unicode();
        if(!((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '-' || u == '_'))
            return false;
    }
    return true;
}

QString LuaSecrets::hostOf(const QUrl& url)
{
    QString host = url.host(QUrl::FullyEncoded).toLower();
    if(host.isEmpty()) return QString();
    if(host.contains(':') && !host.startsWith('[')) host = '[' + host + ']'; // IPv6
    return host + ':' + QString::number(url.port(443));
}

QString LuaSecrets::parseHost(const QString& text)
{
    QString host = text.trimmed();
    if(!host.contains("://")) host.prepend("https://");
    const QUrl url(host, QUrl::StrictMode);
    if(!url.isValid() || url.scheme() != "https" || !url.userInfo().isEmpty() || url.hasQuery() ||
       url.hasFragment() || url.host(QUrl::FullyEncoded).size() > 253 || (!url.path().isEmpty() && url.path() != "/") || url.port(443) < 1)
        return QString();
    return hostOf(url);
}

std::vector<LuaSecrets::Info> LuaSecrets::list() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::vector<Info> result;
    for(const auto& entry : _entries)
    {
        QString host = entry.second.host;
        if(host.endsWith(":443")) host.chop(4);
        result.push_back({ entry.first, host, entry.second.setAt });
    }
    return result;
}

LuaSecrets::Error LuaSecrets::set(const QString& name, const QString& host, const QString& value)
{
    if(!validName(name)) return Error::Name;
    const QString parsed = parseHost(host);
    if(parsed.isEmpty()) return Error::Host;
    if(!validValue(value)) return Error::Value;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if(!_entries.count(name) && int(_entries.size()) >= kMaxSecrets) return Error::TooMany;
        _entries[name] = { parsed, value.toLatin1(), QDateTime::currentDateTimeUtc() };
    }
    notifyChanged();
    return Error::None;
}

bool LuaSecrets::remove(const QString& name)
{
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if(!_entries.erase(name)) return false;
    }
    notifyChanged();
    return true;
}

bool LuaSecrets::contains(const QString& name) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _entries.count(name) > 0;
}

bool LuaSecrets::find(const QString& name, LuaSecret& secret) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    const auto it = _entries.find(name);
    if(it == _entries.end()) return false;
    secret = { name, it->second.host, it->second.value };
    return true;
}

void LuaSecrets::setChangedCallback(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _changed = std::move(callback);
}

void LuaSecrets::notifyChanged() const
{
    std::function<void()> changed;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        changed = _changed;
    }
    if(changed) changed();
}

std::vector<std::pair<std::string, std::string>> LuaSecrets::toKeyValues() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::vector<std::pair<std::string, std::string>> result;
    for(const auto& entry : _entries)
    {
        const QJsonObject json{ { "host", entry.second.host },
                                { "value", QString::fromLatin1(entry.second.value) },
                                { "set", entry.second.setAt.toString(Qt::ISODate) } };
        result.emplace_back(kPrefix + entry.first.toStdString(),
                            QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString());
    }
    return result;
}

bool LuaSecrets::fromKeyValue(const std::string& key, const std::string& value)
{
    if(key.compare(0, kPrefix.size(), kPrefix) != 0) return false;
    const QString name = QString::fromStdString(key.substr(kPrefix.size()));
    const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(value)).object();
    const QString host = parseHost(json.value("host").toString());
    const QString secret = json.value("value").toString();
    // Ours, but malformed: ignored, scripts then get "no secret named ...".
    if(!validName(name) || host.isEmpty() || !validValue(secret)) return true;
    std::lock_guard<std::mutex> lock(_mutex);
    _entries[name] = { host, secret.toLatin1(), QDateTime::fromString(json.value("set").toString(), Qt::ISODate) };
    return true;
}
