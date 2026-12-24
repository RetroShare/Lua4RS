-- IP overview: how your friends connect, as a chart in the Canvas tab. Left:
-- all friend locations by network (clearnet, Tor, I2P). Right: the friends
-- connected right now by IPv4 and IPv6 (each TCP or UDP), Tor and I2P, split
-- into incoming (they connected to you) and outgoing (you connected to them).
-- With UDP both sides connect at the same time, so there the direction only
-- says which side RetroShare picked as the server.
--
-- Click Run.   Access: read-only (works in the sandbox).

local INK, GRID, MUTED = "#222222", "#dddddd", "#888888"
local NETWORKS = { -- name, colour, label colour on the slice
    { "Clearnet", "#257de0", "#ffffff" },
    { "Tor", "#f47230", INK },
    { "I2P", "#00b894", INK },
    { "Tor/I2P, unknown", "#9e9e9e", INK },
}
local INCOMING, OUTGOING = "#6a4ce2", "#f2a600"

local function ipType(address)
    if type(address) ~= "string" then return nil end
    -- Address list entries look like "ipv4://1.2.3.4:port ..." or "ipv6://[..]:port ..."
    local scheme = address:match("^(ipv[46])://")
    if scheme then return scheme end
    -- connectAddr is a bare address: "1.2.3.4" or "2001:db8::1"
    if address:match("^%d+%.%d+%.%d+%.%d+$") then return "ipv4" end
    if address:find(":", 1, true) then return "ipv6" end
    return nil
end

-- Network of a location, by its Tor or I2P address (empty while RetroShare does not know it)
local function network(details)
    if not details.hiddenNode then return "Clearnet" end
    local address = (details.hiddenNodeAddress or ""):lower()
    if address:match("%.onion$") then return "Tor" end
    if address:match("%.i2p$") then return "I2P" end
    return "Tor/I2P, unknown"
end

-- How a connected location is connected right now
local function transport(details)
    if details.connectState == 6 then return "Tor" end -- RS_PEER_CONNECTSTATE_CONNECTED_TOR
    if details.connectState == 7 then return "I2P" end -- RS_PEER_CONNECTSTATE_CONNECTED_I2P
    if details.hiddenNode then
        local kind = network(details)
        return kind == "Tor/I2P, unknown" and "other" or kind
    end
    local version = ({ ipv4 = "IPv4", ipv6 = "IPv6" })[ipType(details.connectAddr)]
    -- RS_PEER_CONNECTSTATE_CONNECTED_TCP and _UDP
    local protocol = ({ [4] = "TCP", [5] = "UDP" })[details.connectState]
    return version and protocol and version .. " " .. protocol or "other"
end

-- Rows of the right chart; those in OPTIONAL only show up when they are used
local ROWS = { "IPv4 TCP", "IPv4 UDP", "IPv6 TCP", "IPv6 UDP", "Tor", "I2P", "other" }
local OPTIONAL = { ["IPv6 UDP"] = true, other = true }

-- Collect
local friends = peers.getFriendList() or {}
local byNetwork, rows, connections, list = {}, {}, 0, {}
local friendsWithIpv6 = 0
for _, row in ipairs(ROWS) do rows[row] = { incoming = 0, outgoing = 0 } end
for _, id in ipairs(friends) do
    local details = peers.getPeerDetails(id)
    if details then
        local kind = network(details)
        byNetwork[kind] = (byNetwork[kind] or 0) + 1
        for _, address in ipairs(details.ipAddressList or {}) do
            if ipType(address) == "ipv6" then friendsWithIpv6 = friendsWithIpv6 + 1 break end
        end
        if peers.isOnline(id) then
            local via = transport(details)
            local direction = details.actAsServer and "incoming" or "outgoing"
            rows[via][direction] = rows[via][direction] + 1
            connections = connections + 1
            local name = details.name or id
            if (details.location or "") ~= "" then name = name .. " (" .. details.location .. ")" end
            list[#list + 1] = string.format("%-8s %-8s %s", via, direction, name)
        end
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

local W, H = 700, 370
canvas.size(W, H)
canvas.clear("#ffffff")
canvas.text(W / 2, 24, "How your friends connect", INK, 18, "center")

-- Left: pie of all locations by network, from 12 o'clock clockwise
local CX, CY, R = 120, 185, 90
canvas.text(175, 62, string.format("All %d locations, by network", #friends), INK, 13, "center")
if #friends == 0 then
    canvas.text(175, CY, "No friends yet.", MUTED, 14, "center")
else
    local slices = {}
    for _, net in ipairs(NETWORKS) do
        if (byNetwork[net[1]] or 0) > 0 then slices[#slices + 1] = { net, byNetwork[net[1]] } end
    end
    local angle = 90
    for _, slice in ipairs(slices) do
        local span = -360 * slice[2] / #friends
        canvas.pie(CX, CY, R, angle, span, slice[1][2])
        angle = angle + span
    end
    if #slices > 1 then -- a thin white gap between slices
        angle = 90
        for _, slice in ipairs(slices) do
            local a = math.rad(angle)
            canvas.line(CX, CY, CX + R * math.cos(a), CY - R * math.sin(a), "#ffffff", 2)
            angle = angle - 360 * slice[2] / #friends
        end
    end
    angle = 90
    for _, slice in ipairs(slices) do
        local span = -360 * slice[2] / #friends
        if slice[2] / #friends >= 0.08 then
            local middle = math.rad(angle + span / 2)
            local d = #slices == 1 and 0 or 0.62 * R -- a full circle: label in the centre
            canvas.text(CX + d * math.cos(middle), CY - d * math.sin(middle), tostring(slice[2]),
                        slice[1][3], 13, "center")
        end
        angle = angle + span
    end
    for i, slice in ipairs(slices) do
        local y = CY - (#slices - 1) * 13 + (i - 1) * 26
        canvas.rect(230, y - 7, 14, 14, slice[1][2])
        canvas.text(252, y, string.format("%s %d", slice[1][1], slice[2]), INK, 13)
    end
end

-- Right: connected now, a bar per transport, incoming and outgoing stacked
local X, Y, BW = 460, 110, 205 -- left edge of the bars, first row, plot width
canvas.text(X + BW / 2 - 20, 62, string.format("Connected now: %d", connections), INK, 13, "center")
canvas.rect(X - 10, 80, 12, 12, INCOMING)
canvas.text(X + 8, 86, "incoming", INK, 12)
canvas.rect(X + 90, 80, 12, 12, OUTGOING)
canvas.text(X + 108, 86, "outgoing", INK, 12)
local shownRows = {}
for _, row in ipairs(ROWS) do
    if not OPTIONAL[row] or rows[row].incoming + rows[row].outgoing > 0 then shownRows[#shownRows + 1] = row end
end
local largest = 0
for _, row in ipairs(shownRows) do largest = math.max(largest, rows[row].incoming + rows[row].outgoing) end
local max = math.max(niceMax(largest), 5)
local ROW, BAR = 32, 20
local bottom = Y + #shownRows * ROW - (ROW - BAR) / 2
for i = 0, 5 do
    local gx = X + BW * i / 5
    canvas.line(gx, Y - 6, gx, bottom, GRID, 1)
    canvas.text(gx, bottom + 12, string.format("%d", math.floor(max * i / 5 + 0.5)), MUTED, 10, "center")
end
for i, row in ipairs(shownRows) do
    local y = Y + (i - 1) * ROW
    local counts = rows[row]
    canvas.text(X - 10, y + BAR / 2, row, INK, 13, "right")
    local wIn = BW * counts.incoming / max
    local wOut = BW * counts.outgoing / max
    if wIn > 0 then canvas.rect(X, y, wIn, BAR, INCOMING) end
    if wOut > 0 then canvas.rect(X + wIn + (wIn > 0 and 2 or 0), y, wOut, BAR, OUTGOING) end
    if wIn >= 20 then canvas.text(X + wIn / 2, y + BAR / 2, tostring(counts.incoming), "#ffffff", 12, "center") end
    if wOut >= 20 then canvas.text(X + wIn + 2 + wOut / 2, y + BAR / 2, tostring(counts.outgoing), INK, 12, "center") end
    local total = counts.incoming + counts.outgoing
    canvas.text(X + wIn + wOut + 8, y + BAR / 2, tostring(total), INK, 12)
end
canvas.line(X, Y - 6, X, bottom, INK, 1.5)

canvas.text(W - 10, H - 12, string.format("%d of %d locations with an IPv6 address, %s", friendsWithIpv6,
                                          #friends, os.date("%Y-%m-%d %H:%M")), MUTED, 10, "right")

-- List
rs.clear()
for _, net in ipairs(NETWORKS) do
    if byNetwork[net[1]] then rs.print(string.format("%-14s %d", net[1], byNetwork[net[1]])) end
end
rs.print(friendsWithIpv6 .. " of " .. #friends .. " locations with an IPv6 address")
rs.print("--------------------")
rs.print("Connected now: " .. connections)
table.sort(list)
for _, line in ipairs(list) do rs.print(line) end
print("See the Canvas tab for the chart.")
