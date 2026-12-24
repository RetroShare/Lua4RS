-- Friends' versions: which RetroShare versions your friends' locations use,
-- as a pie chart in the Canvas tab and as a list.
--
-- RetroShare only knows the version of a friend that was online since it
-- started. This script remembers the last version of each location in its
-- store, so the chart fills up over time.
-- Click Run, or let it run regularly, e.g. a timer every hour (Automation tab).
-- @trigger every 1 hour
-- Access: read-only (works in the sandbox).

-- Settings
local SLICES = 6              -- most common versions with their own slice; the rest is "other"
local IGNORE_UNKNOWN = true   -- chart only known versions (the footer says how many are known)

local COLORS = { "#4e79a7", "#f28e2b", "#e15759", "#76b7b2", "#59a14f", "#edc948", "#b07aa1" }
local UNKNOWN_COLOR, INK, MUTED = "#bbbbbb", "#222222", "#888888"

-- Coarse version for the chart: "0.6.7" from "0.6.7.2" or "v0.6.7-1180-g0e7c5a3",
-- "older" for old "Revision 1234" strings, otherwise the first word (other
-- programs, e.g. "Foo 50463-gd41" -> "Foo")
local function versionOf(reported)
    if reported:match("Revision") then return "older" end
    return reported:match("(%d+%.%d+%.%d+)") or reported:match("^(%a[%w%-_]*)") or reported:sub(1, 20)
end

-- Collect: remember what discovery reports now (as reported, grouped only
-- for the chart), forget former friends
local known = store.get("versions") or {}
local current, names = {}, {}
for _, id in ipairs(peers.getFriendList() or {}) do
    local reported = disc.getPeerVersion(id)
    if type(reported) == "string" and reported:match("%S") then
        known[id] = reported:match("^%s*(.-)%s*$"):sub(1, 40)
    end
    current[id] = known[id] or false
    local name = peers.getPeerName(id)
    names[id] = (type(name) == "string" and name ~= "") and name or id
end
for id in pairs(known) do
    if current[id] == nil then known[id] = nil end
end
store.set("versions", known)

-- Order in the legend: version numbers newest first ("0.6.10" before "0.6.9"),
-- then other programs by name, then "older"
local function newer(a, b)
    local x, y = { a:match("^(%d+)%.(%d+)%.(%d+)$") }, { b:match("^(%d+)%.(%d+)%.(%d+)$") }
    local function rank(v, parts) return #parts > 0 and 1 or v == "older" and 3 or 2 end
    local ra, rb = rank(a, x), rank(b, y)
    if ra ~= rb then return ra < rb end
    if ra ~= 1 then return a:lower() < b:lower() end
    for i = 1, 3 do
        if tonumber(x[i]) ~= tonumber(y[i]) then return tonumber(x[i]) > tonumber(y[i]) end
    end
    return false
end

-- Count per version: the most common ones get a slice, shown newest first
local counts, total, unknown = {}, 0, 0
for _, version in pairs(current) do
    total = total + 1
    if version then
        local coarse = versionOf(version)
        counts[coarse] = (counts[coarse] or 0) + 1
    else
        unknown = unknown + 1
    end
end
local slices = {}
for version, count in pairs(counts) do slices[#slices + 1] = { version, count } end
table.sort(slices, function(a, b)
    if a[2] ~= b[2] then return a[2] > b[2] end
    return newer(a[1], b[1])
end)
local other = 0
if #slices > SLICES + 1 then
    for i = #slices, SLICES + 1, -1 do other = other + table.remove(slices, i)[2] end
end
table.sort(slices, function(a, b) return newer(a[1], b[1]) end)
if other > 0 then slices[#slices + 1] = { "other", other } end
for i, slice in ipairs(slices) do slice[3] = COLORS[(i - 1) % #COLORS + 1] end
local known_count = total - unknown
if unknown > 0 and not IGNORE_UNKNOWN then slices[#slices + 1] = { "unknown", unknown, UNKNOWN_COLOR } end
local shown = IGNORE_UNKNOWN and known_count or total

-- Chart: pie from 12 o'clock clockwise, legend on the right
local W, H, CX, CY, R = 560, 340, 170, 185, 120
canvas.size(W, H)
canvas.clear("#ffffff")
canvas.text(W / 2, 24, "RetroShare versions of your friends", INK, 18, "center")
if total == 0 then
    canvas.text(W / 2, H / 2, "No friends yet.", MUTED, 14, "center")
elseif shown == 0 then
    canvas.text(W / 2, H / 2 - 10, "No versions known yet.", MUTED, 14, "center")
    canvas.text(W / 2, H / 2 + 12, "Run again after friends were online.", MUTED, 12, "center")
else
    local angle = 90
    for _, slice in ipairs(slices) do
        local span = -360 * slice[2] / shown
        canvas.pie(CX, CY, R, angle, span, slice[3])
        if slice[2] / shown >= 0.08 then
            local middle = math.rad(angle + span / 2)
            local d = slice[2] == shown and 0 or 0.65 * R -- a full circle: label in the centre
            canvas.text(CX + d * math.cos(middle), CY - d * math.sin(middle),
                        tostring(slice[2]), slice[3] == UNKNOWN_COLOR and INK or "#ffffff", 13, "center")
        end
        angle = angle + span
    end
    local lx, ly = 330, CY - (#slices - 1) * 13
    for i, slice in ipairs(slices) do
        local y = ly + (i - 1) * 26
        canvas.rect(lx, y - 7, 14, 14, slice[3])
        canvas.text(lx + 22, y, string.format("%s (%d)", slice[1], slice[2]), INK, 13)
    end
end
if total > 0 then
    canvas.text(W - 10, H - 12, string.format("%d of %d locations known, %s", known_count, total,
                                              os.date("%Y-%m-%d %H:%M")), MUTED, 10, "right")
end

-- List
rs.clear()
local lines = {}
for id, version in pairs(current) do lines[#lines + 1] = (version or "unknown") .. "  " .. names[id] end
table.sort(lines)
for _, line in ipairs(lines) do rs.print(line) end
print("See the Canvas tab for the chart.")
