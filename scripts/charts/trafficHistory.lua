-- Traffic history: how much RetroShare received and sent per day over the
-- last 30 days, as a chart in the Canvas tab, and which friends it was with.
-- RetroShare counts only since it started; each run adds what came since the
-- last run to the current day, kept in the script's store (one entry per day,
-- between runs and restarts). The first run only notes where the counters are.
--
-- The day totals are exact. The friends are close: the traffic of a friend
-- who disconnects between two runs since the last run is missing, and only the
-- 25 friends with the most traffic of each day are kept.
--
-- Needs regular runs, e.g. a timer every 15 minutes (Automation tab).
-- @trigger every 15 minutes
-- Access: read-only (works in the sandbox).

-- Settings
local DAYS = 30 -- days kept and shown
local TOP = 10  -- friends in the list next to the chart
local KEEP = 25 -- friends kept per day (the rest is added up as "others"; keeps the store small)
local ANONYMOUS = false -- true: "Friend 1", "Friend 2", ... instead of names, e.g. to share the chart

local INK, MUTED, GRID = "#222222", "#888888", "#e2e2e2"
local RECEIVED, SENT = "#257de0", "#f47230"

-- Bytes since the last run: a counter smaller than before has started again
-- (RetroShare restarted, or a friend reconnected)
local function delta(current, last)
    if last == nil then return 0 end
    return current >= last and current - last or current
end

-- One decimal; Lua would use the system's decimal comma in some languages
local function decimal(value)
    return (string.format("%.1f", value):gsub(",", "."))
end

local UNITS = { "B", "KB", "MB", "GB", "TB" }
local function bytes(value)
    local unit = 1
    while value >= 1024 and unit < #UNITS do value, unit = value / 1024, unit + 1 end
    return (unit == 1 or value >= 10) and string.format("%d %s", math.floor(value + 0.5), UNITS[unit])
                                      or decimal(value) .. " " .. UNITS[unit]
end

local function niceMax(value)
    if value <= 0 then return 1 end
    local power = 10 ^ math.floor(math.log(value, 10))
    for _, factor in ipairs({ 1, 2, 2.5, 5, 10 }) do
        if value <= factor * power then return factor * power end
    end
    return 10 * power
end

-- The shown days, oldest first, as "YYYY-MM-DD" (noon, so a DST change does not skip a day)
local now = os.time()
local noon = os.date("*t", now)
noon.hour, noon.min, noon.sec = 12, 0, 0
noon = os.time(noon)
local shown = {}
for i = DAYS - 1, 0, -1 do shown[#shown + 1] = os.date("%Y-%m-%d", noon - i * 86400) end
local today, oldest = shown[#shown], shown[1]

-- Load
local last = store.get("last")
local days = store.get("days") or {}
local friends = store.get("friends") or {}
local since = store.get("since")

-- Sample: the total and each connected friend
local sumIn, sumOut = config.getTrafficSum()
local rates = config.getAllBandwidthRates() or {}
local day = days[today] or { received = 0, sent = 0 }
local dayFriends = friends[today] or {}
if last then
    day.received = day.received + delta(sumIn, last.received)
    day.sent = day.sent + delta(sumOut, last.sent)
    for ssl, rate in pairs(rates) do
        local before = last.peers and last.peers[ssl] or { received = 0, sent = 0 } -- connected since the last run
        local got, gave = delta(rate.totalIn, before.received), delta(rate.totalOut, before.sent)
        if got + gave > 0 then
            local friend = peers.getGPGId(ssl) or ssl
            local entry = dayFriends[friend] or { received = 0, sent = 0 }
            entry.received, entry.sent = entry.received + got, entry.sent + gave
            dayFriends[friend] = entry
        end
    end
    -- only the KEEP friends with the most traffic today, the rest added up
    local list = {}
    for friend, entry in pairs(dayFriends) do
        if friend ~= "others" then list[#list + 1] = { friend = friend, entry = entry } end
    end
    if #list > KEEP then
        table.sort(list, function(a, b)
            return a.entry.received + a.entry.sent > b.entry.received + b.entry.sent
        end)
        local others = dayFriends.others or { received = 0, sent = 0 }
        for i = KEEP + 1, #list do
            others.received = others.received + list[i].entry.received
            others.sent = others.sent + list[i].entry.sent
            dayFriends[list[i].friend] = nil
        end
        dayFriends.others = others
    end
    days[today], friends[today] = day, dayFriends
else
    since = now
end
local seen = {}
for ssl, rate in pairs(rates) do seen[ssl] = { received = rate.totalIn, sent = rate.totalOut } end
-- keep only the shown days (ISO dates compare as strings)
for date in pairs(days) do if date < oldest then days[date] = nil end end
for date in pairs(friends) do if date < oldest then friends[date] = nil end end
store.set("last", { received = sumIn, sent = sumOut, peers = seen })
store.set("days", days)
store.set("friends", friends)
store.set("since", since)

-- Friends over the shown days, most traffic first
local totals = {}
for _, perFriend in pairs(friends) do
    for friend, entry in pairs(perFriend) do
        if friend == "others" then goto continue end
        local total = totals[friend] or { friend = friend, received = 0, sent = 0 }
        total.received, total.sent = total.received + entry.received, total.sent + entry.sent
        totals[friend] = total
        ::continue::
    end
end
local ranking = {}
for _, total in pairs(totals) do ranking[#ranking + 1] = total end
table.sort(ranking, function(a, b)
    if a.received + a.sent ~= b.received + b.sent then return a.received + a.sent > b.received + b.sent end
    return a.friend < b.friend
end)

local function friendName(friend, rank)
    if ANONYMOUS then return "Friend " .. rank end
    local name = peers.getGPGName(friend)
    if name == nil or name == "" then name = peers.getPeerName(friend) end
    if name == nil or name == "" then return "former friend " .. friend:sub(1, 8) end
    return name
end

local function shorten(text, length)
    if utf8.len(text) == nil or utf8.len(text) <= length then return text end
    return text:sub(1, utf8.offset(text, length) - 1) .. "…"
end

-- Chart
local W, H = 860, 380
canvas.size(W, H)
canvas.clear("#ffffff")
canvas.text(W / 2, 24, "Traffic per day", INK, 18, "center")
canvas.text(W / 2, 46, string.format("received and sent, last %d days%s", DAYS,
            since and (", counted since " .. os.date("%Y-%m-%d %H:%M", since)) or ""), MUTED, 12, "center")
-- legend
canvas.rect(W / 2 - 92, 64, 12, 12, RECEIVED)
canvas.text(W / 2 - 74, 70, "received", INK, 12)
canvas.rect(W / 2 + 14, 64, 12, 12, SENT)
canvas.text(W / 2 + 32, 70, "sent", INK, 12)

-- Days: received up, sent down from the middle line, one scale for both
local X, PW, MY, HH = 80, 420, 210, 105
local largest = 0
for _, date in ipairs(shown) do
    local entry = days[date]
    if entry then largest = math.max(largest, entry.received, entry.sent) end
end
largest = math.max(largest, 1024 * 1024) -- at least 1 MB, also without data
local unit = 1
while largest >= 1024 ^ unit and unit < #UNITS - 1 do unit = unit + 1 end
local scale = 1024 ^ (unit - 1)
local max = niceMax(largest / scale) * scale
local function label(value)
    local number = value / scale
    return (number == math.floor(number) and string.format("%d", number) or decimal(number)) .. " " .. UNITS[unit]
end
for _, f in ipairs({ -1, -0.5, 0.5, 1 }) do
    canvas.line(X, MY - f * HH, X + PW, MY - f * HH, GRID, 1)
    canvas.text(X - 8, MY - f * HH, label(math.abs(f) * max), MUTED, 10, "right")
end
local SLOT = PW / DAYS
local BAR = math.max(2, SLOT - 4)
for i, date in ipairs(shown) do
    local entry = days[date]
    local x = X + (i - 1) * SLOT + (SLOT - BAR) / 2
    if entry then
        local up, down = HH * entry.received / max, HH * entry.sent / max
        if up > 0 then canvas.rect(x, MY - 1 - up, BAR, up, RECEIVED) end
        if down > 0 then canvas.rect(x, MY + 1, BAR, down, SENT) end
    end
    if (DAYS - i) % 7 == 0 then
        canvas.text(x + BAR / 2, MY + HH + 14, i == #shown and "today" or date:sub(6), MUTED, 10, "center")
    end
end
canvas.line(X, MY, X + PW, MY, MUTED, 1)
canvas.text(X - 8, MY, "0", MUTED, 10, "right")

-- Top friends: received and sent side by side in one bar
local RX, NAME, BW = 540, 92, 150
canvas.text(RX, 102, string.format("Friends with the most traffic (%d days)", DAYS), INK, 13)
local most = ranking[1] and (ranking[1].received + ranking[1].sent) or 0
if #ranking == 0 then
    canvas.text(RX, 130, last and "no traffic with friends yet" or "no data yet, counting from now on", MUTED, 12)
end
for i = 1, math.min(TOP, #ranking) do
    local total = ranking[i]
    local y = 112 + i * 22
    canvas.text(RX, y, shorten(friendName(total.friend, i), 13), INK, 12)
    local wIn, wOut = BW * total.received / most, BW * total.sent / most
    if wIn > 0 then canvas.rect(RX + NAME, y - 7, math.max(1, wIn), 14, RECEIVED) end
    if wOut > 0 then canvas.rect(RX + NAME + wIn + (wIn > 0 and 2 or 0), y - 7, math.max(1, wOut), 14, SENT) end
    canvas.text(W - 12, y, bytes(total.received + total.sent), INK, 11, "right")
end
canvas.text(W - 10, H - 12, os.date("%Y-%m-%d %H:%M", now), MUTED, 10, "right")

-- List: the same numbers as text
rs.clear()
if not last then rs.print("First run: counting starts now.") end
for i = #shown, 1, -1 do
    local entry = days[shown[i]]
    if entry then
        rs.print(string.format("%s  received %10s  sent %10s", shown[i], bytes(entry.received), bytes(entry.sent)))
    end
end
if #ranking > 0 then
    rs.print(string.format("Friends with the most traffic (%d days):", DAYS))
    for i = 1, math.min(TOP, #ranking) do
        local total = ranking[i]
        rs.print(string.format("%2d. %-24s received %10s  sent %10s", i, shorten(friendName(total.friend, i), 24),
                 bytes(total.received), bytes(total.sent)))
    end
end
print("See the Canvas tab for the chart.")
