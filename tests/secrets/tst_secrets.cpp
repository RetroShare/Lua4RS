// Tests for the secrets of http.*: rules, storage. What is sent: tests/http.
// Build: qmake secrets.pro && make && ./tst_secrets
#include <cstdio>

#include <QCoreApplication>

#include "LuaSecrets.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)
using Error = LuaSecrets::Error;
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);

    // hosts: one spelling, no port means 443
    CHECK(LuaSecrets::parseHost("ntfy.sh") == "ntfy.sh:443");
    CHECK(LuaSecrets::parseHost(" NTFY.sh ") == "ntfy.sh:443");
    CHECK(LuaSecrets::parseHost("https://ntfy.sh/") == "ntfy.sh:443");
    CHECK(LuaSecrets::parseHost("ntfy.sh:8443") == "ntfy.sh:8443");
    CHECK(LuaSecrets::parseHost("[::1]:8443") == "[::1]:8443");
    CHECK(LuaSecrets::parseHost(QString::fromUtf8("b\xc3\xbc" "cher.example")) == "xn--bcher-kva.example:443");
    for(const char* host : {"", " ", "http://ntfy.sh", "ftp://a.b", "user@ntfy.sh", "ntfy.sh/topic", "ntfy.sh?a=b",
                            "ntfy.sh#a", "a b.c", "ntfy.sh:0", "ntfy.sh:99999"})
        check(LuaSecrets::parseHost(host).isEmpty(), host, __LINE__);
    CHECK(LuaSecrets::hostOf(QUrl("https://API.telegram.org/bot1/x?y")) == "api.telegram.org:443");

    LuaSecrets secrets;
    int changes = 0;
    secrets.setChangedCallback([&]() { ++changes; });

    // rules; a refused one changes nothing
    CHECK(secrets.set("", "a.b", "12345678") == Error::Name);
    CHECK(secrets.set("a b", "a.b", "12345678") == Error::Name);
    CHECK(secrets.set(QString(65, 'a'), "a.b", "12345678") == Error::Name);
    CHECK(secrets.set("a", "a.b/c", "12345678") == Error::Host);
    CHECK(secrets.set("a", "a.b", "1234567") == Error::Value);
    CHECK(secrets.set("a", "a.b", "1234 5678") == Error::Value);
    CHECK(secrets.set("a", "a.b", "12345678\r\nX: y") == Error::Value);
    CHECK(secrets.set("a", "a.b", QString::fromUtf8("1234567\xc3\xa4")) == Error::Value);
    CHECK(secrets.set("a", "a.b", QString(4001, 'x')) == Error::Value);
    CHECK(secrets.list().empty() && changes == 0);

    CHECK(secrets.set("ntfy", "ntfy.sh", "tk_\"quoted\\\"") == Error::None);
    CHECK(secrets.set("Bot-1", "https://api.telegram.org:8443/", "123:ABC-def") == Error::None);
    CHECK(changes == 2 && secrets.contains("ntfy") && !secrets.contains("NTFY"));
    CHECK(secrets.list().size() == 2 && secrets.list()[0].host == "api.telegram.org:8443" && secrets.list()[1].host == "ntfy.sh");

    LuaSecret s;
    CHECK(secrets.find("ntfy", s) && s.name == "ntfy" && s.host == "ntfy.sh:443" && s.value == "tk_\"quoted\\\"");
    CHECK(!secrets.find("other", s));

    // saved and loaded again
    LuaSecrets loaded;
    for(const auto& kv : secrets.toKeyValues()) CHECK(loaded.fromKeyValue(kv.first, kv.second));
    CHECK(loaded.toKeyValues() == secrets.toKeyValues() && loaded.toKeyValues().size() == 2);
    CHECK(loaded.find("ntfy", s) && s.value == "tk_\"quoted\\\"");
    CHECK(loaded.list()[0].setAt.isValid());

    // malformed entries are ours but ignored, other keys are not ours
    CHECK(!loaded.fromKeyValue("L4R_MCP_TOKEN", "x"));
    for(const char* value : {"", "x", "{}", "{\"host\":\"a.b\",\"value\":\"short\"}", "{\"host\":\"\",\"value\":\"12345678\"}"})
        CHECK(loaded.fromKeyValue("L4R_SECRET:bad", value));
    CHECK(loaded.fromKeyValue("L4R_SECRET:", "{\"host\":\"a.b:443\",\"value\":\"12345678\"}"));
    CHECK(loaded.list().size() == 2);

    // replace and remove
    CHECK(secrets.set("ntfy", "push.example", "another-value") == Error::None && secrets.list().size() == 2);
    CHECK(secrets.find("ntfy", s) && s.host == "push.example:443" && s.value == "another-value");
    changes = 0;
    CHECK(secrets.remove("ntfy") && !secrets.remove("ntfy") && changes == 1 && !secrets.find("ntfy", s));

    {   // the limit: the largest ones together still load (RsSerialiser::MAX_SERIAL_SIZE)
        LuaSecrets full;
        const QString value(LuaSecrets::kMaxValue, '"'); // twice as long in JSON
        const QString host = QString(60, 'a') + '.' + QString(60, 'b') + '.' + QString(60, 'c') + '.' + QString(60, 'd') + ".example:65535";
        for(int i = 0; i < LuaSecrets::kMaxSecrets; ++i)
            CHECK(full.set(QString::number(i).rightJustified(LuaSecrets::kMaxName, 'n'), host, value) == Error::None);
        const QString first = QString::number(0).rightJustified(LuaSecrets::kMaxName, 'n');
        CHECK(full.set("one-more", "a.b", "12345678") == Error::TooMany && !full.contains("one-more"));
        CHECK(full.set(first, host, value) == Error::None); // replacing still works
        size_t size = 100;
        for(const auto& kv : full.toKeyValues()) size += kv.first.size() + kv.second.size() + 100; // headers of RetroShare
        CHECK(size < 262143);
        CHECK(full.remove(first) && full.set("one-more", "a.b", "12345678") == Error::None);
    }
    CHECK(LuaSecrets::parseHost(QString(300, 'a')).isEmpty());

    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
