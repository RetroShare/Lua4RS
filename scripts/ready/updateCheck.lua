-- updateCheck: asks GitHub whether there is a newer RetroShare or plugin.
--
-- Click Run now and then, or let a timer run it (e.g. once a day).
-- @trigger every 1 day
-- Access: fetches data from the web, so approve it as "Write" first.
-- GitHub sees your IP address (Tor nodes ask through Tor).
--
-- RetroShare release builds are compared with the latest release, builds from git
-- with the newest commit. RetroShare stores its commit when qmake or cmake runs:
-- after "git pull", run that again too, or this script keeps counting old commits.

-- Plugins to check: name -> GitHub repository. Only for plugins that report their
-- git commit as revision (see rs.plugins).
local PLUGINS = {
    ["Backgammon"] = "defnax/backgammon",
    ["Discord Bridge"] = "defnax/discord",
    ["FriendMap"] = "RetroShare/FriendsMap",
    ["Lua4RS"] = "RetroShare/Lua4RS",
    ["QtPaint"] = "RetroShare/QtPaint",
    ["Remote Desktop"] = "defnax/RemoteDesktop",
    ["RetroAI"] = "defnax/RetroAI",
    ["RetroChess"] = "RetroShare/RetroChess",
    ["RetroGames"] = "defnax/retroGames",
    ["RetroGit"] = "defnax/retroGit",
    ["RsWiki"] = "defnax/RsWiki",
}

local API = "https://api.github.com/repos/"

local function fetch(path)
    local body, err, status = http.get(API .. path)
    if not body then
        if status == 403 or status == 429 then
            err = "GitHub's request limit is reached (60 per hour and address), try again later"
        end
        return nil, err, status
    end
    return jsonapi.decode(body)
end

-- "0.6.7.3-1180-g0e7c5a3d5-dirty" -> "0e7c5a3d5", 1180 (commits since the tag)
local function commitOf(version)
    local commits, hash = version:match("%-(%d+)%-g(%x+)")
    if hash then return hash, tonumber(commits) end
    -- a clone without tags has only the commit
    if not version:find(".", 1, true) then return version:match("^%x%x%x%x%x%x%x+") end
end

local function checkCommit(name, repo, hash)
    -- HEAD is the main branch; page 2 leaves out the list of changed files (2 MB)
    local result, err, status = fetch(repo .. "/compare/" .. hash .. "...HEAD?per_page=1&page=2")
    if not result then
        if status == 404 then err = "commit " .. hash .. " is not on GitHub (local build?)" end
        rs.print(name .. ": " .. tostring(err))
        return
    end
    if result.ahead_by == 0 then
        rs.print(name .. " is up to date.")
    else
        rs.print(name .. ": " .. result.ahead_by .. " new commits, see " .. result.html_url)
    end
    if result.behind_by > 0 then
        rs.print("Your " .. name .. " also has " .. result.behind_by .. " commits that are not on the main branch.")
    end
end

-- "older", "current", or "unclear" if the running version has fewer numbers
-- (0.6.7 could be 0.6.7.1 or 0.6.7.2)
local function compareVersions(running, latest)
    local own = {}
    for n in (running:match("^[%d.]+") or ""):gmatch("%d+") do own[#own + 1] = tonumber(n) end
    local i = 0
    for n in latest:gmatch("%d+") do
        i = i + 1
        if not own[i] then return "unclear" end
        if own[i] ~= tonumber(n) then return own[i] < tonumber(n) and "older" or "current" end
    end
    return "current"
end

local function checkRetroShare()
    local version = rs.version()
    rs.print("Running RetroShare " .. version.gui .. " (libretroshare " .. version.lib .. ")")

    local hash, commits = commitOf(version.gui)
    if hash and commits ~= 0 then
        checkCommit("RetroShare", "RetroShare/RetroShare", hash)
        return
    end

    local release, err = fetch("RetroShare/RetroShare/releases/latest")
    if not release then
        rs.print("RetroShare: " .. tostring(err))
        return
    end

    local result = compareVersions(version.gui, release.tag_name)
    if result == "older" then
        rs.print("New release " .. release.tag_name .. ": " .. release.html_url)
    elseif result == "current" then
        rs.print("RetroShare is up to date, the latest release is " .. release.tag_name .. ".")
    else
        -- This build does not know its exact version, but libretroshare does.
        rs.print("The exact RetroShare version is unknown (latest release: " .. release.tag_name .. "), checking libretroshare instead.")
        local libHash = commitOf(version.lib)
        if libHash then
            checkCommit("libretroshare", "RetroShare/libretroshare", libHash)
        else
            rs.print("libretroshare does not know its commit either.")
        end
    end
end

local function checkPlugins()
    for _, plugin in ipairs(rs.plugins()) do
        local repo = PLUGINS[plugin.name]
        if repo and plugin.revision == 0 then
            rs.print(plugin.name .. " " .. plugin.version .. " does not know its commit.")
        elseif repo then
            checkCommit(plugin.name .. " " .. plugin.version, repo, string.format("%07x", plugin.revision))
        end
    end
end

checkRetroShare()
checkPlugins()
