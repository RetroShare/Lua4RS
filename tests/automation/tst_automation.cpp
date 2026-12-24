// Tests for the Automation tab, no RetroShare needed.
// Build: qmake automation.pro && make && QT_QPA_PLATFORM=offscreen ./tst_automation
#include <cstdio>

#include <QApplication>
#include <QCheckBox>
#include <QDateTimeEdit>
#include <QPushButton>
#include <QSpinBox>

#include "AutomationTab.h"
#include "LuaEventCatalog.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

using State = Lua4RSTextEdit::LineMark::State;

const uint kUnknownEvent = 4711;

// line 1: timer, line 2: event, line 3: not valid
const QString kCode = "-- Sync.\n-- @trigger every 1 hour\n-- @trigger event mail_received\n-- @trigger event nope\nlocal x\n";

State mark(const AutomationTab& tab, int line) { return tab.triggerMarks(kCode).value(line).state; }

void settingsRoundTrip()
{
    AutomationTab tab;
    int changes = 0;
    QObject::connect(&tab, &AutomationTab::changed, [&changes]() { ++changes; });

    LuaTriggers t;
    t.every = true; t.everyAmount = 7; t.everyUnit = 2;
    t.once = true; t.onceAt = QDateTime(QDate(2030, 5, 6), QTime(7, 8));
    t.startup = true;
    t.eventIds = { kUnknownEvent, L4R_MAIL_RECEIVED };
    t.window = true; t.windowFrom = QTime(6, 0); t.windowTo = QTime(9, 30);
    tab.load(true, t);
    CHECK(changes == 0); // loading is not a change by the user
    const LuaTriggers r = tab.triggers();
    CHECK(tab.automatic());
    CHECK(r.every && r.everyAmount == 7 && r.everyUnit == 2);
    CHECK(r.once && r.onceAt == t.onceAt);
    CHECK(r.startup && !r.shutdown);
    CHECK(r.eventIds == t.eventIds); // unknown ids survive
    CHECK(r.window && r.windowFrom == t.windowFrom && r.windowTo == t.windowTo);

    tab.load(false, LuaTriggers()); // nothing left of the script before
    const LuaTriggers empty = tab.triggers();
    CHECK(changes == 0);
    CHECK(!tab.automatic() && !empty.every && !empty.once && !empty.startup && !empty.shutdown && !empty.window);
    CHECK(empty.eventIds.isEmpty());

    // every event of the catalog has an entry
    for(const LuaEventInfo& e : luaEventCatalog())
    {
        LuaTriggers one;
        one.eventIds = { e.id };
        tab.load(true, one);
        CHECK(tab.triggers().eventIds == one.eventIds);
    }

    tab.findChild<QCheckBox*>("cbx_enable")->click();
    CHECK(changes == 1);
    CHECK(!tab.findChild<QCheckBox*>("cb_every")->isEnabled());
}

void unknownEvents()
{
    AutomationTab tab;
    LuaTriggers t;
    t.eventIds = { kUnknownEvent };
    tab.load(true, t);
    auto remove = tab.findChild<QPushButton*>();
    CHECK(remove && !remove->isHidden());
    if(!remove) return;
    remove->click();
    CHECK(tab.triggers().eventIds.isEmpty());
    tab.saved();
    CHECK(remove->isHidden());
    CHECK(tab.triggers().eventIds.isEmpty()); // also gone in the next save
    tab.load(true, t);
    CHECK(tab.triggers().eventIds == t.eventIds);
}

void problems()
{
    AutomationTab tab;
    LuaTriggers t;
    CHECK(tab.problem().title.isEmpty());
    t.once = true; t.onceAt = QDateTime::currentDateTime().addSecs(-60);
    tab.load(true, t);
    CHECK(!tab.problem().title.isEmpty());
    tab.load(false, t); // switched off: may stay in the past
    CHECK(tab.problem().title.isEmpty());

    LuaTriggers w;
    w.window = true; w.windowFrom = QTime(9, 0); w.windowTo = QTime(9, 0);
    tab.load(true, w);
    CHECK(!tab.problem().title.isEmpty());
    w.windowTo = QTime(10, 0);
    tab.load(true, w);
    CHECK(tab.problem().title.isEmpty());

    LuaTriggers e;
    e.every = true; e.everyAmount = 100000; e.everyUnit = 4;
    tab.load(true, e);
    CHECK(!tab.problem().title.isEmpty());
}

void suggestions()
{
    AutomationTab tab;
    // New script: each click sets up its own line only.
    tab.load(false, LuaTriggers());
    CHECK(tab.triggerMarks(kCode).size() == 3);
    CHECK(mark(tab, 1) == State::Available && mark(tab, 2) == State::Available && mark(tab, 3) == State::Invalid);
    CHECK(!tab.applySuggestion(kCode, 1).isEmpty());
    CHECK(tab.automatic());
    CHECK(mark(tab, 1) == State::Active && mark(tab, 2) == State::Available);
    CHECK(!tab.applySuggestion(kCode, 2).isEmpty());
    CHECK(mark(tab, 1) == State::Active && mark(tab, 2) == State::Active);

    // Automation off with triggers still set from earlier: only the clicked one.
    LuaTriggers t;
    t.every = true; t.everyAmount = 1; t.everyUnit = 2;
    t.once = true; t.onceAt = QDateTime::currentDateTime().addDays(-1);
    t.startup = t.shutdown = true;
    t.eventIds = { L4R_MAIL_RECEIVED, L4R_LOBBY_MESSAGERECEIVED };
    tab.load(false, t);
    CHECK(mark(tab, 1) == State::Available && mark(tab, 2) == State::Available); // set, but not running
    tab.applySuggestion(kCode, 2);
    LuaTriggers r = tab.triggers();
    CHECK(tab.automatic() && !r.every && !r.once && !r.startup && !r.shutdown);
    CHECK(r.eventIds == QList<uint>{ L4R_MAIL_RECEIVED });
    CHECK(mark(tab, 1) == State::Available && mark(tab, 2) == State::Active);

    // Automation on: the others stay, only the interval is replaced.
    t.once = false; t.everyAmount = 5;
    t.eventIds = { L4R_LOBBY_MESSAGERECEIVED };
    tab.load(true, t);
    CHECK(mark(tab, 1) == State::Available);
    tab.applySuggestion(kCode, 1);
    r = tab.triggers();
    CHECK(r.every && r.everyAmount == 1 && r.everyUnit == 2 && r.startup && r.shutdown);
    CHECK(r.eventIds == QList<uint>{ L4R_LOBBY_MESSAGERECEIVED });

    // Same interval in another unit; the icon follows changes in the tab.
    t.everyAmount = 60; t.everyUnit = 1;
    tab.load(true, t);
    CHECK(mark(tab, 1) == State::Active);
    tab.findChild<QSpinBox*>("spb_everycount")->setValue(61);
    CHECK(mark(tab, 1) == State::Available);

    // No valid suggestion in that line: nothing happens.
    int changes = 0;
    QObject::connect(&tab, &AutomationTab::changed, [&changes]() { ++changes; });
    CHECK(tab.applySuggestion(kCode, 0).isEmpty() && tab.applySuggestion(kCode, 3).isEmpty());
    CHECK(changes == 0);
}
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    settingsRoundTrip();
    unknownEvents();
    problems();
    suggestions();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
