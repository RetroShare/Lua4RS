-- Canvas demo: a bar chart and a pie chart with legend, drawn in the Canvas tab.
--
-- Click Run, then open the Canvas tab.   Access: read-only (works in the sandbox).
-- The data is made up: replace it with your own, e.g. from peers.* or store.get.

local W, H = 820, 420
local BACKGROUND, INK, GRID, MUTED = "#ffffff", "#222222", "#dddddd", "#888888"
local COLORS = { "#4e79a7", "#f28e2b", "#e15759", "#76b7b2", "#59a14f", "#edc948" }

-- Made-up data
local traffic = { -- MB per day
    { "Mon", 120 }, { "Tue", 95 }, { "Wed", 180 }, { "Thu", 140 },
    { "Fri", 210 }, { "Sat", 60 }, { "Sun", 75 },
}
local services = { -- MB per service
    { "Files", 120 }, { "Channels", 55 }, { "Forums", 40 }, { "Chat", 35 }, { "Mail", 15 },
}

-- Chart helpers (the sandbox has no require, so they live in the script)

-- Axis maximum: 1, 2, 2.5 or 5 times a power of ten, at least value
local function niceMax(value)
    if value <= 0 then return 1 end
    local power = 10 ^ math.floor(math.log(value, 10))
    for _, factor in ipairs({ 1, 2, 2.5, 5, 10 }) do
        if value <= factor * power then return factor * power end
    end
    return 10 * power
end

-- Bar chart in the box x, y, w, h; data = { { label, value }, ... }
local function barChart(x, y, w, h, data, title, unit)
    canvas.text(x + w / 2, y - 22, title, INK, 15, "center")
    local largest, top = 0, 1
    for i, item in ipairs(data) do
        if item[2] > largest then largest, top = item[2], i end
    end
    local max = niceMax(largest)

    -- grid with labels, and the unit as a vertical axis title
    local steps = 5
    for i = 0, steps do
        local gy = y + h - h * i / steps
        canvas.line(x, gy, x + w, gy, GRID, 1)
        canvas.text(x - 8, gy, string.format("%g", max * i / steps), INK, 11, "right")
    end
    canvas.text(x - 48, y + h / 2, unit, INK, 12, "center", -90)

    -- bars, labels, and a triangle above the largest bar
    local slot = w / #data
    local barWidth = slot * 0.6
    for i, item in ipairs(data) do
        local barHeight = h * item[2] / max
        local bx = x + (i - 1) * slot + (slot - barWidth) / 2
        canvas.rect(bx, y + h - barHeight, barWidth, barHeight, COLORS[1])
        canvas.text(bx + barWidth / 2, y + h + 14, item[1], INK, 11, "center")
        if i == top then
            local cx, ty = bx + barWidth / 2, y + h - barHeight - 6
            canvas.polygon({ cx - 7, ty - 12, cx + 7, ty - 12, cx, ty }, COLORS[3])
        end
    end
    canvas.line(x, y, x, y + h, INK, 1.5)
    canvas.line(x, y + h, x + w, y + h, INK, 1.5)
end

-- Pie chart around cx, cy with a legend at lx, ly
local function pieChart(cx, cy, r, data, title, lx, ly)
    canvas.text(cx, cy - r - 22, title, INK, 15, "center")
    local total = 0
    for _, item in ipairs(data) do total = total + item[2] end
    if total <= 0 then return end

    -- From 12 o'clock clockwise: start at 90 degrees, negative spans.
    local angle = 90
    for i, item in ipairs(data) do
        local color = COLORS[(i - 1) % #COLORS + 1]
        local span = -360 * item[2] / total
        canvas.pie(cx, cy, r, angle, span, color)
        local share = item[2] / total
        if share >= 0.08 then -- percentage inside larger slices
            local middle = math.rad(angle + span / 2)
            canvas.text(cx + 0.65 * r * math.cos(middle), cy - 0.65 * r * math.sin(middle),
                        string.format("%d%%", math.floor(share * 100 + 0.5)), "#ffffff", 12, "center")
        end
        angle = angle + span

        -- legend entry
        local ey = ly + (i - 1) * 22
        canvas.rect(lx, ey - 6, 12, 12, color)
        canvas.text(lx + 18, ey, item[1] .. " (" .. item[2] .. ")", INK, 12)
    end
end

canvas.size(W, H)
canvas.clear(BACKGROUND)
canvas.text(W / 2, 22, "Lua4RS canvas demo (made-up data)", INK, 18, "center")
barChart(90, 90, 340, 260, traffic, "Traffic per day", "MB")
pieChart(570, 220, 105, services, "Traffic per service", 700, 150)
canvas.text(W - 10, H - 12, "drawn " .. os.date("%Y-%m-%d %H:%M"), MUTED, 10, "right")

print("Done - see the Canvas tab.")
