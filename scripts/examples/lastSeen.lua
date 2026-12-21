-- Last seen: when your friends were last connected, as a bar chart in the
-- Canvas tab. The list names those not seen for over six months, candidates
-- for cleaning up the friend list (see also buryTheDead).
--
-- Click Run.   Access: read-only (works in the sandbox).

-- Settings
local PER_PERSON = false -- false: count each location; true: each friend, by their latest location

local DAY = 24 * 60 * 60
local BUCKETS = { -- upper limit in seconds since the last connection
    { "online", nil, "#2e7d32" },
    { "< 1 day", DAY, "#66bb6a" },
    { "< 1 week", 7 * DAY, "#9ccc65" },
    { "< 1 month", 30 * DAY, "#fdd835" },
    { "< 6 months", 182 * DAY, "#fb8c00" },
    { "longer", math.huge, "#e53935" },
    { "never", nil, "#9e9e9e" },
}
local INK, GRID, MUTED = "#222222", "#dddddd", "#888888"

-- Collect: seconds since the last connection, 0 = online, false = never
local now = os.time()
local seen, names = {}, {}
for _, id in ipairs(peers.getFriendList() or {}) do
    local details = peers.getPeerDetails(id) or {}
    local key = PER_PERSON and details.gpg_id or id
    local age
    if peers.isOnline(id) then age = 0
    elseif (details.lastConnect or 0) > 0 then age = math.max(0, now - details.lastConnect)
    else age = false end
    -- several locations of one person: keep the most recent
    if seen[key] == nil or (age and (seen[key] == false or age < seen[key])) then seen[key] = age end
    if not names[key] then
        local name = details.name or ""
        if not PER_PERSON and (details.location or "") ~= "" then name = name .. " (" .. details.location .. ")" end
        names[key] = name ~= "" and name or key
    end
end

-- Count per bucket; remember who was not seen for long
local counts, total, gone = {}, 0, {}
for i = 1, #BUCKETS do counts[i] = 0 end
for key, age in pairs(seen) do
    local bucket
    if age == 0 then bucket = 1
    elseif age == false then bucket = #BUCKETS
    else
        for i = 2, #BUCKETS - 1 do
            if age < BUCKETS[i][2] then bucket = i break end
        end
    end
    counts[bucket] = counts[bucket] + 1
    total = total + 1
    if bucket >= #BUCKETS - 1 then
        gone[#gone + 1] = { names[key], age and math.floor(age / DAY) or nil }
    end
end

-- Axis maximum: 1, 2, 2.5 or 5 times a power of ten, at least value
local function niceMax(value)
    if value <= 0 then return 1 end
    local power = 10 ^ math.floor(math.log(value, 10))
    for _, factor in ipairs({ 1, 2, 2.5, 5, 10 }) do
        if value <= factor * power then return factor * power end
    end
    return 10 * power
end

-- Chart
local W, H = 620, 360
local X, Y, CW, CH = 70, 70, 520, 220 -- plot area
canvas.size(W, H)
canvas.clear("#ffffff")
canvas.text(W / 2, 26, PER_PERSON and "When your friends were last online"
                                   or "When your friends' locations were last online", INK, 18, "center")
local largest = 0
for _, count in ipairs(counts) do largest = math.max(largest, count) end
local max = math.max(niceMax(largest), 5) -- whole numbers on a short axis
local steps = 5
for i = 0, steps do
    local gy = Y + CH - CH * i / steps
    canvas.line(X, gy, X + CW, gy, GRID, 1)
    canvas.text(X - 8, gy, string.format("%d", math.floor(max * i / steps + 0.5)), INK, 11, "right")
end
canvas.text(X - 44, Y + CH / 2, PER_PERSON and "friends" or "locations", INK, 12, "center", -90)

local slot = CW / #BUCKETS
local barWidth = slot * 0.65
for i, bucket in ipairs(BUCKETS) do
    local h = CH * counts[i] / max
    local bx = X + (i - 1) * slot + (slot - barWidth) / 2
    canvas.rect(bx, Y + CH - h, barWidth, h, bucket[3])
    if counts[i] > 0 then
        canvas.text(bx + barWidth / 2, Y + CH - h - 10, tostring(counts[i]), INK, 12, "center")
    end
    canvas.text(bx + barWidth / 2, Y + CH + 16, bucket[1], INK, 12, "center")
end
canvas.line(X, Y + CH, X + CW, Y + CH, INK, 1.5)
canvas.text(W - 10, H - 12, string.format("%d %s, %s", total, PER_PERSON and "friends" or "locations",
                                          os.date("%Y-%m-%d %H:%M")), MUTED, 10, "right")

-- List
rs.clear()
for i, bucket in ipairs(BUCKETS) do rs.print(string.format("%-12s %d", bucket[1], counts[i])) end
if #gone > 0 then
    table.sort(gone, function(a, b) return (a[2] or math.huge) > (b[2] or math.huge) end)
    rs.print("--------------------")
    rs.print("Not seen for over six months:")
    for _, entry in ipairs(gone) do
        rs.print(entry[2] and string.format("%5d days  %s", entry[2], entry[1]) or ("never       " .. entry[1]))
    end
end
print("See the Canvas tab for the chart.")
