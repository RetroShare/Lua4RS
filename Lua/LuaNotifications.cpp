#include "LuaNotifications.h"

#include <QStringList>

namespace {
const std::string kScriptsKey = "L4R_NOTIFY_SCRIPTS";
const std::string kFailuresKey = "L4R_NOTIFY_FAILURES";
const int kWordBreak = 30; // a word this long gets a break opportunity

bool isBidiControl(char16_t c)
{
    return c == 0x061C || c == 0x200E || c == 0x200F ||
           (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

// Cut at most `length` UTF-16 units without splitting a surrogate pair.
QString cut(const QString& text, int length)
{
    if(text.size() <= length) return text;
    if(length > 0 && text.at(length - 1).isHighSurrogate()) --length;
    return text.left(length);
}
}

QString LuaNotifications::clean(const QString& text, int maxLength, int maxLines)
{
    QString plain;
    plain.reserve(text.size());
    for(const QChar c : text)
    {
        const char16_t u = c.unicode();
        if(u == '\n' || u == 0x2028 || u == 0x2029) plain += QLatin1Char('\n');
        else if(u == '\t') plain += QLatin1Char(' ');
        else if(c.category() == QChar::Other_Control || isBidiControl(u)) continue;
        else plain += c;
    }

    QStringList lines = plain.split(QLatin1Char('\n'));
    for(QString& line : lines)
        while(!line.isEmpty() && line.at(line.size() - 1).isSpace()) line.chop(1);
    while(!lines.isEmpty() && lines.first().isEmpty()) lines.removeFirst();
    while(!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    bool shortened = false;
    if(lines.size() > maxLines)
    {
        lines = lines.mid(0, maxLines);
        shortened = true;
    }
    QString joined = lines.join(QLatin1Char('\n'));
    if(joined.size() > maxLength)
    {
        joined = cut(joined, maxLength - 1);
        shortened = true;
    }
    if(shortened) joined += QChar(0x2026); // …

    // Words longer than the toaster is wide would not wrap.
    QString result;
    result.reserve(joined.size() + joined.size() / kWordBreak);
    int run = 0;
    for(int i = 0; i < joined.size(); ++i)
    {
        const QChar c = joined.at(i);
        if(c.isSpace()) run = 0;
        else if(++run > kWordBreak && !c.isLowSurrogate())
        {
            result += QChar(0x200B); // zero width space
            run = 1;
        }
        result += c;
    }
    return result;
}

LuaNotifications::Result LuaNotifications::post(Message message)
{
    message.script = clean(message.script, kMaxTitle, 1);
    message.title = clean(message.title, kMaxTitle, 1);
    message.text = clean(message.text, kMaxText, kMaxLines);
    std::function<void()> bell;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if(!(message.kind == Kind::Script ? _scripts : _failures)) return Result::Off;
        if(int(_queue.size()) >= kMaxQueued) { ++_dropped; return Result::Full; }
        _queue.push_back(std::move(message));
        bell = _bell;
    }
    if(bell) bell();
    return Result::Queued;
}

std::optional<LuaNotifications::Message> LuaNotifications::take()
{
    std::lock_guard<std::mutex> lock(_mutex);
    if(_queue.empty()) return std::nullopt;
    Message message = std::move(_queue.front());
    _queue.pop_front();
    return message;
}

int LuaNotifications::takeDropped()
{
    std::lock_guard<std::mutex> lock(_mutex);
    const int dropped = _dropped;
    _dropped = 0;
    return dropped;
}

bool LuaNotifications::hasWaiting() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return !_queue.empty() || _dropped;
}

void LuaNotifications::clear()
{
    std::lock_guard<std::mutex> lock(_mutex);
    _queue.clear();
    _dropped = 0;
}

bool LuaNotifications::enabled(Kind kind) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return kind == Kind::Script ? _scripts : _failures;
}

void LuaNotifications::setEnabled(Kind kind, bool enabled)
{
    std::function<void()> changed;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        bool& flag = kind == Kind::Script ? _scripts : _failures;
        if(flag == enabled) return;
        flag = enabled;
        if(!enabled)
        {
            for(auto it = _queue.begin(); it != _queue.end();)
                it = it->kind == kind ? _queue.erase(it) : it + 1;
            if(kind == Kind::Script) _dropped = 0;
        }
        changed = _changed;
    }
    if(changed) changed();
}

void LuaNotifications::setBell(std::function<void()> bell)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _bell = std::move(bell);
}

void LuaNotifications::setChangedCallback(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _changed = std::move(callback);
}

std::vector<std::pair<std::string, std::string>> LuaNotifications::toKeyValues() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return { { kScriptsKey, _scripts ? "1" : "0" }, { kFailuresKey, _failures ? "1" : "0" } };
}

bool LuaNotifications::fromKeyValue(const std::string& key, const std::string& value)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if(key == kScriptsKey) _scripts = value != "0";
    else if(key == kFailuresKey) _failures = value != "0";
    else return false;
    return true;
}
