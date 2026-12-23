#ifndef LUA_NOTIFICATIONS_H
#define LUA_NOTIFICATIONS_H

#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QString>

// Desktop notifications of scripts (rs.notify) and of failed automatic runs,
// shown as RetroShare toasters. The Lua worker adds messages, the GUI thread
// takes them when RetroShare asks the plugin for a toaster (see
// gui/Lua4RSToasterNotify). No RetroShare dependency here, for tests.
//
// Two switches on RetroShare's Notify page, kept in Lua4RS's signed config:
// script messages and failed runs. Switching one off drops what waits.
class LuaNotifications
{
public:
    enum class Kind { Script, Failure };

    struct Message
    {
        Kind kind = Kind::Script;
        QString script;   // shown fixed in the header: "Lua4RS · <script>"
        QString title;
        QString text;
    };

    static const int kMaxQueued = 20;
    static const int kMaxTitle = 100;
    static const int kMaxText = 500;
    static const int kMaxLines = 8;

    enum class Result { Queued, Off, Full };

    // Any thread. Cleans the texts, then rings the bell (asks RetroShare to
    // fetch a toaster) outside the lock.
    Result post(Message message);
    // GUI thread: the next message to show, or nullopt.
    std::optional<Message> take();
    // GUI thread: messages dropped because the queue was full since the last call.
    int takeDropped();
    bool hasWaiting() const;
    void clear();

    bool enabled(Kind kind) const;
    void setEnabled(Kind kind, bool enabled);  // off: drops waiting messages of that kind

    void setBell(std::function<void()> bell);
    void setChangedCallback(std::function<void()> callback);
    std::vector<std::pair<std::string, std::string>> toKeyValues() const;
    bool fromKeyValue(const std::string& key, const std::string& value); // false: not ours

    // Plain one-line or multi-line text that cannot pretend to be something
    // else: no control or bidi characters, at most maxLength characters and
    // maxLines lines, long words get break opportunities.
    static QString clean(const QString& text, int maxLength, int maxLines);

private:
    mutable std::mutex _mutex;
    std::deque<Message> _queue;
    int _dropped = 0;
    bool _scripts = true;
    bool _failures = true;
    std::function<void()> _bell;
    std::function<void()> _changed;
};

#endif // LUA_NOTIFICATIONS_H
