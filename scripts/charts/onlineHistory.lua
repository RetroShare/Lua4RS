-- Online history: when your friends are online, as a heatmap of weekday and
-- hour in the Canvas tab (average number online). Each run adds one sample to
-- the current hour, kept in the script's store (168 cells, between runs and
-- restarts); the list shows the same numbers as a table.
--
-- Needs regular runs, e.g. a timer every 15 minutes (Automation tab). A run
-- sooner than 5 minutes after the last sample only redraws.
-- @trigger every 15 minutes
-- Access: read-only (works in the sandbox).

-- Settings
local PER_PERSON = false -- false: count online locations; true: friends with at least one online location
local MIN_GAP = 5 * 60   -- seconds between two samples

local INK, MUTED, EMPTY = "#222222", "#888888", "#eeeeee"
local DAYS = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" }
-- one blue, light to dark: average 0 is the lightest step, the busiest cell the darkest
local RAMP = { "#cce3fd", "#b6d5f8", "#9dc8f7", "#84b9f3", "#6aabf1", "#519ced", "#338ced",
               "#257de0", "#2370cd", "#1b64be", "#1757ac", "#0f4a96", "#0e3d7e" }

-- Cell 1..168 of a time: Monday 0:00 is 1, Sunday 23:00 is 168 (local time)
local function cellOf(time)
    local t = os.date("*t", time)
    return ((t.wday + 5) % 7) * 24 + t.hour + 1
end

local function onlineNow()
    local online = peers.getOnlineList() or {}
    if not PER_PERSON then return #online end
    local persons, count = {}, 0
    for _, id in ipairs(online) do
        local pgp = peers.getGPGId(id)
        if pgp and not persons[pgp] then persons[pgp], count = true, count + 1 end
    end
    return count
end

-- Load: sums and sample counts per cell, kept separately for each way of counting
local KEY = PER_PERSON and "friends" or "locations"
local week = store.get(KEY) or {}
local sum, samples = week.sum or {}, week.samples or {}
for i = 1, 168 do sum[i], samples[i] = sum[i] or 0, samples[i] or 0 end
local old = store.get("history") -- samples of earlier versions of this script (locations)
if old then
    if not PER_PERSON then
        for _, sample in ipairs(old) do
            local cell = cellOf(sample.time)
            sum[cell], samples[cell] = sum[cell] + sample.online, samples[cell] + 1
        end
        week.since = week.since or (old[1] and old[1].time)
    end
    store.set("history", nil)
end

-- Sample
local now = os.time()
local current = onlineNow()
if now - (week.last or 0) >= MIN_GAP then
    local cell = cellOf(now)
    sum[cell], samples[cell] = sum[cell] + current, samples[cell] + 1
    week.last = now
    week.since = week.since or now
end
week.sum, week.samples = sum, samples
store.set(KEY, week) -- written when the run ends

-- Averages
local average, busiest, total = {}, nil, 0
for i = 1, 168 do
    if samples[i] > 0 then
        average[i] = sum[i] / samples[i]
        if not busiest or average[i] > average[busiest] then busiest = i end
        total = total + samples[i]
    end
end
local max = busiest and average[busiest] or 0

local function colour(value)
    if max <= 0 then return RAMP[1] end
    return RAMP[1 + math.floor(value / max * (#RAMP - 1) + 0.5)]
end

-- One decimal; Lua would use the system's decimal comma in some languages
local function decimal(value)
    return (string.format("%.1f", value):gsub(",", "."))
end

local function cellName(cell)
    return string.format("%s %02d:00", DAYS[(cell - 1) // 24 + 1], (cell - 1) % 24)
end

-- Chart
local W, H = 720, 330
local X, Y, CW, CH = 60, 72, 26, 26 -- first cell, cell size (with a 2 px gap)
canvas.size(W, H)
canvas.clear("#ffffff")
canvas.text(W / 2, 24, PER_PERSON and "When your friends are online" or "When your friends' locations are online",
            INK, 18, "center")
canvas.text(W / 2, 46, string.format("average number online per weekday and hour, %d sample%s%s", total,
            total == 1 and "" or "s",
            week.since and (" since " .. os.date("%Y-%m-%d", week.since)) or ""), MUTED, 12, "center")
for day = 1, 7 do
    local y = Y + (day - 1) * CH
    canvas.text(X - 10, y + CH / 2 - 1, DAYS[day], INK, 12, "right")
    for hour = 0, 23 do
        local cell = (day - 1) * 24 + hour + 1
        canvas.rect(X + hour * CW, y, CW - 2, CH - 2, average[cell] and colour(average[cell]) or EMPTY)
    end
end
for hour = 0, 23, 3 do
    canvas.text(X + hour * CW + (CW - 2) / 2, Y + 7 * CH + 10, tostring(hour), MUTED, 11, "center")
end
-- the current hour, outlined
local nowCell = cellOf(now)
local nx, ny = X + (nowCell - 1) % 24 * CW - 1, Y + (nowCell - 1) // 24 * CH - 1
canvas.line(nx, ny, nx + CW, ny, INK, 2)
canvas.line(nx + CW, ny, nx + CW, ny + CH, INK, 2)
canvas.line(nx + CW, ny + CH, nx, ny + CH, INK, 2)
canvas.line(nx, ny + CH, nx, ny, INK, 2)

-- Legend: the colour steps from 0 to the busiest average, and "no data"
local LY = Y + 7 * CH + 34
canvas.text(X, LY + 6, "0", INK, 11, "right")
for i, step in ipairs(RAMP) do canvas.rect(X + 6 + (i - 1) * 14, LY, 14, 12, step) end
canvas.text(X + 12 + #RAMP * 14, LY + 6, decimal(max), INK, 11)
canvas.rect(X + 70 + #RAMP * 14, LY, 12, 12, EMPTY)
canvas.text(X + 88 + #RAMP * 14, LY + 6, "no data yet", INK, 11)
canvas.text(X + 24 * CW - 2, LY + 6, string.format("now (%s): %d online", cellName(nowCell), current), INK, 11, "right")
canvas.text(W - 10, H - 12, os.date("%Y-%m-%d %H:%M", now), MUTED, 10, "right")

-- List: the same numbers as a table
rs.clear()
local header = "     "
for hour = 0, 23 do header = header .. string.format("%4d", hour) end
rs.print(header)
for day = 1, 7 do
    local line = DAYS[day] .. "  "
    for hour = 0, 23 do
        local value = average[(day - 1) * 24 + hour + 1]
        line = line .. (value and string.format("%4.0f", value) or "   .")
    end
    rs.print(line)
end
if busiest then rs.print(string.format("Busiest: %s, %s online on average", cellName(busiest), decimal(max))) end
print("See the Canvas tab for the chart.")
