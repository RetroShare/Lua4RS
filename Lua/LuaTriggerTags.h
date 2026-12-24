#pragma once
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include "LuaContainer.h"
#include "LuaEventCatalog.h"

// Triggers a script suggests in its header, the comment lines ("--") it starts with:
//   -- @trigger every 15 minutes
//   -- @trigger event mail_received
// Only a suggestion the editor shows next to the line: the triggers that count
// are those set by the user (or MCP set_triggers). Other @tags are ignored.
struct LuaTriggerTag
{
    enum class Error { None, Syntax, Interval, SecondTimer, UnknownEvent };

    int line = 0;           // 0-based
    Error error = Error::None;
    bool every = false;     // repeat timer, else an event
    uint amount = 0;
    uint unit = 0;          // as LuaTriggers::everyUnit
    uint eventId = 0;
};

inline QList<LuaTriggerTag> luaTriggerTags(const QString& code)
{
    static const QRegularExpression tagLine("^--\\s*@trigger(?:\\s+(.*))?$");
    static const QRegularExpression everyArgs("^every\\s+([0-9]{1,6})\\s+([a-z]+)$");
    static const QRegularExpression eventArgs("^event\\s+(\\S+)$");
    QList<LuaTriggerTag> tags;
    bool haveTimer = false;
    int start = 0;
    for(int line = 0; start <= code.size(); ++line)
    {
        int end = int(code.indexOf('\n', start));
        if(end < 0) end = int(code.size());
        const QString text = code.mid(start, end - start).trimmed();
        start = end + 1;
        // "--[[" opens a block comment: not a header line
        if(!text.startsWith("--") || text.startsWith("--[[") || text.startsWith("--[=")) break;
        const auto match = tagLine.match(text);
        if(!match.hasMatch()) continue;

        LuaTriggerTag tag;
        tag.line = line;
        const QString args = match.captured(1).trimmed();
        const auto every = everyArgs.match(args);
        const auto event = eventArgs.match(args);
        if(every.hasMatch())
        {
            tag.every = true;
            tag.amount = every.captured(1).toUInt();
            tag.unit = 5;
            const QString unit = every.captured(2);
            for(uint i = 0; i < 5; ++i) // "hours" or "hour"
            {
                const QString name = QLatin1String(LuaTriggers::kUnitNames[i]);
                if(unit == name || unit + "s" == name) tag.unit = i;
            }
            const quint64 seconds = LuaTriggers::intervalSeconds(tag.amount, tag.unit);
            if(tag.unit > 4) tag.error = LuaTriggerTag::Error::Syntax;
            // The minimum of MCP set_triggers: an agent must not get around it with a suggestion.
            else if(seconds < LuaTriggers::kMinAgentSeconds || tag.amount > LuaTriggers::kMaxAmount)
                tag.error = LuaTriggerTag::Error::Interval;
            else if(haveTimer) tag.error = LuaTriggerTag::Error::SecondTimer;
            else haveTimer = true;
        }
        else if(event.hasMatch())
        {
            const LuaEventInfo* info = luaEventByName(event.captured(1));
            if(info) tag.eventId = info->id;
            else tag.error = LuaTriggerTag::Error::UnknownEvent;
        }
        else tag.error = LuaTriggerTag::Error::Syntax;
        tags << tag;
    }
    return tags;
}
