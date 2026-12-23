// Tests for the notification queue behind rs.notify (LuaNotifications).
// Build: qmake notifications.pro && make && ./tst_notifications
#include <cstdio>

#include "LuaNotifications.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

LuaNotifications::Message message(const QString& title, LuaNotifications::Kind kind = LuaNotifications::Kind::Script)
{
    LuaNotifications::Message m;
    m.kind = kind;
    m.script = "a.lua";
    m.title = title;
    m.text = "text";
    return m;
}
} // namespace

int main()
{
    using N = LuaNotifications;
    const QChar ellipsis(0x2026), zwsp(0x200B);

    // clean: plain, no control or bidi characters, limited.
    {
        CHECK(N::clean("Hello", 100, 1) == "Hello");
        CHECK(N::clean(QString("a\tb\x01" "c\r"), 100, 1) == "a bc");
        const QString bidi = QString("evil") + QChar(0x202E) + "txt.exe" + QChar(0x2066);
        CHECK(N::clean(bidi, 100, 1) == "eviltxt.exe");
        CHECK(N::clean("\n\nline1  \nline2\n\n", 100, 5) == "line1\nline2");
        CHECK(N::clean("1\n2\n3", 100, 2) == QString("1\n2") + ellipsis);
        CHECK(N::clean("one line\nsecond", 100, 1) == QString("one line") + ellipsis);
        CHECK(N::clean(QString(10, 'x'), 5, 1) == QString(4, 'x') + ellipsis);
        CHECK(N::clean(QString(10, 'x'), 5, 1).size() == 5);
        CHECK(N::clean("<b>bold</b>", 100, 1) == "<b>bold</b>"); // shown as text, not markup
        // An emoji (surrogate pair) is never cut in half.
        const QString emoji = QString("ab") + QChar(0xD83D) + QChar(0xDE00) + "cd";
        const QString cut = N::clean(emoji, 4, 1);
        CHECK(cut == QString("ab") + ellipsis);
        // Long words get break opportunities, short ones stay as they are.
        const QString word(70, 'w');
        const QString broken = N::clean(word, 500, 1);
        CHECK(broken.count(zwsp) == 2);
        CHECK(QString(broken).remove(zwsp) == word);
        CHECK(N::clean("short words only", 500, 1).count(zwsp) == 0);
        // Joiners inside emoji sequences stay (only bidi controls go).
        const QString family = QString(QChar(0x200D));
        CHECK(N::clean(family, 10, 1) == family);
    }

    // Queue: order, bell, limit, dropped count.
    {
        N n;
        int rings = 0;
        n.setBell([&rings]() { ++rings; });
        CHECK(n.post(message("1")) == N::Result::Queued);
        CHECK(n.post(message("2")) == N::Result::Queued);
        CHECK(rings == 2);
        CHECK(n.hasWaiting());
        auto m = n.take();
        CHECK(m && m->title == "1" && m->script == "a.lua" && m->text == "text");
        CHECK(n.take()->title == "2");
        CHECK(!n.take());
        CHECK(!n.hasWaiting());

        for(int i = 0; i < N::kMaxQueued; ++i) n.post(message(QString::number(i)));
        CHECK(n.post(message("over")) == N::Result::Full);
        CHECK(n.post(message("over")) == N::Result::Full);
        CHECK(rings == 2 + N::kMaxQueued);
        while(n.take()) {}
        CHECK(n.hasWaiting()); // the summary of dropped ones
        CHECK(n.takeDropped() == 2);
        CHECK(n.takeDropped() == 0);
        CHECK(!n.hasWaiting());
        // Texts are cleaned on the way in.
        LuaNotifications::Message long_ = message(QString(300, 't'));
        n.post(long_);
        CHECK(n.take()->title.remove(zwsp).size() == N::kMaxTitle);
    }

    // Switches: off drops waiting messages of that kind and refuses new ones.
    {
        N n;
        int changes = 0;
        n.setChangedCallback([&changes]() { ++changes; });
        n.post(message("s"));
        n.post(message("f", N::Kind::Failure));
        n.setEnabled(N::Kind::Script, false);
        CHECK(changes == 1);
        CHECK(n.post(message("s2")) == N::Result::Off);
        CHECK(n.post(message("f2", N::Kind::Failure)) == N::Result::Queued);
        CHECK(n.take()->title == "f");
        CHECK(n.take()->title == "f2");
        CHECK(!n.take());
        n.setEnabled(N::Kind::Script, false); // no change, no callback
        CHECK(changes == 1);

        auto kv = n.toKeyValues();
        N loaded;
        for(const auto& entry : kv) CHECK(loaded.fromKeyValue(entry.first, entry.second));
        CHECK(!loaded.enabled(N::Kind::Script));
        CHECK(loaded.enabled(N::Kind::Failure));
        CHECK(!loaded.fromKeyValue("L4R_MCP_ENABLED", "1"));
        N fresh;
        CHECK(fresh.enabled(N::Kind::Script) && fresh.enabled(N::Kind::Failure)); // default on
    }

    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
