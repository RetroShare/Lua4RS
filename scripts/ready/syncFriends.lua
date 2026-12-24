-- SyncFriends: keeps the friend lists of your own nodes in sync over (distant)
-- mail. Every mail carries the sender's complete friend list ("state", not
-- tickets), so late or duplicate mails do no harm.
--
-- Trigger: the event "A mail arrives" (Automation tab): applies received lists.
-- Also needs regular runs, e.g. a timer every hour: sends the list when it
-- changed, and at least once a day.
-- @trigger event mail_received
-- @trigger every 1 hour
-- Needs sandbox-write: reads mail and invites (sensitive), adds friends (write).
--
-- Delivery is left to RetroShare: a mail waits in the outbox until the
-- partner's node confirms it, and RetroShare retries on its own. While one of
-- our lists to a partner waits there, the partner gets no new one, so a partner
-- that is offline for weeks finds one mail, not one per day. When it comes
-- back, the waiting list arrives at once and the current one follows with our
-- next run. Received lists are never answered: each side sends on its own.
--
-- Confirmed does not mean processed (script off on the partner, or our mail
-- rejected by its distant-mail permission). So every list also says which of
-- the recipient's lists the sender got last; a partner that keeps naming an old
-- one is reported in the log.
--
-- Every run logs one line per partner (sent, waiting or up to date, and why).
-- If nothing seems to happen, read that log first.
--
-- Configuration. It is part of the approved code: changing it needs a new approval.
local SEND_AS        = "<own identity id>"         -- own identity the mails come from
local SEND_TO        = { "<partner identity id>" } -- identities that get my friend list
local ACCEPT_FROM    = { "<partner identity id>" } -- identities that may change my friends
local REMOVE_FRIENDS = false           -- also remove friends the partner removed
local RESEND_SECONDS = 24 * 3600       -- send the list at least this often
local DRY_RUN        = true            -- only log friend add/remove (mails are still sent)

local SUBJECT  = "[Lua4RS SyncFriends]"
local PROTOCOL = 2
local GRACE    = 3600 -- clock difference between the nodes, plus time to process a list

local function contains(list, value)
    for _, v in ipairs(list) do if v == value then return true end end
    return false
end

-- Human-readable duration, integer only (no locale-dependent decimals).
local function duration(s)
    s = math.max(0, math.floor(s))
    if s < 90 then return s .. "s" end
    if s < 90 * 60 then return math.floor(s / 60) .. "m" end
    if s < 48 * 3600 then return math.floor(s / 3600) .. "h" end
    return math.floor(s / 86400) .. "d"
end

local function stamp(t) return os.date("%Y-%m-%d %H:%M", t) end

-- Every change to friends goes through here: with DRY_RUN (and in test runs)
-- it is only logged.
local dryRun = DRY_RUN
local function act(what, f, ...)
    if dryRun then print("would " .. what) return true end
    local ok = f(...)
    print((ok and "" or "FAILED: ") .. what)
    return ok
end

-- Own friend list: friends[pgpId] = { pgpId, name, locations = { {sslId, name, invite} } }
local function ownFriends()
    local byPgp, order = {}, {}
    for _, ssl in ipairs(peers.getFriendList() or {}) do
        local d = peers.getPeerDetails(ssl)
        if d and d.gpg_id then
            local f = byPgp[d.gpg_id]
            if not f then
                f = { pgpId = d.gpg_id, name = d.name or "", locations = jsonapi.array() }
                byPgp[d.gpg_id] = f
                order[#order + 1] = d.gpg_id
            end
            local invite = peers.getShortInvite(ssl)
            if invite then
                f.locations[#f.locations + 1] = { sslId = ssl, name = d.location or "", invite = invite }
            end
        end
    end
    table.sort(order)
    local list = jsonapi.array()
    for _, pgp in ipairs(order) do list[#list + 1] = byPgp[pgp] end
    return list
end

-- Order-independent summary of a list, to notice changes.
local function fingerprint(friends)
    local keys = {}
    for _, f in ipairs(friends) do
        for _, l in ipairs(f.locations) do keys[#keys + 1] = f.pgpId .. "/" .. l.sslId end
    end
    table.sort(keys)
    return table.concat(keys, ",")
end

-- Store layout:
--   contact:<id> our last list to the partner: time (also its "sent" field),
--                fingerprint, deliveredAt (when we first saw it gone from the
--                outbox, i.e. confirmed)
--   partner:<id> the partner's last list we applied: sent (its clock), time
--                (ours, when we got it), pgpIds, got (newest of our lists it
--                had then), lagging (it does not process our lists)

-- Our lists still waiting in the outbox: waiting[identity] = time sent.
-- nil if the outbox cannot be read (e.g. in test runs).
local function waitingLists()
    local ok, list = pcall(mail.getMessageSummaries, "outbox")
    if not ok or type(list) ~= "table" then return nil end
    local waiting = {}
    for _, m in ipairs(list) do
        if m.title == SUBJECT then
            for _, d in ipairs(m.destinations or {}) do
                waiting[d.address] = math.min(waiting[d.address] or m.time, m.time)
            end
        end
    end
    return waiting
end

-- Notes when our last list to `id` was confirmed (first run that sees it gone
-- from the outbox: a little late, never early).
local function noteDelivery(id, c, waiting)
    if waiting and c.time and not c.deliveredAt and not waiting[id] then
        c.deliveredAt = os.time()
        store.set("contact:" .. id, c)
    end
end

-- What we know about the partner's side, for the log.
local function partnerState(p, c)
    if not p.time then return "no list from it yet" end
    local s = "its last list came " .. duration(os.time() - p.time) .. " ago"
    if p.lagging then
        s = s .. "; it does not process our lists (see WARNING)"
    elseif c.time and (p.got or 0) >= c.time then
        s = s .. ", it has our current list"
    end
    return s
end

local function warnLagging(id)
    print(("WARNING: %s confirms our lists but does not process them. On that node check:"
        .. " SyncFriends enabled with the event \"A mail arrives\", approved as sandbox-write,"
        .. " our identity in ACCEPT_FROM, and its distant-mail permission"):format(id))
end

-- Sends the own list to every partner in SEND_TO for which it is due. Logs one
-- line per partner (sent / skipped, with the reason).
local function sendList()
    local waiting = waitingLists()
    if not waiting then
        print("cannot read the outbox: not sending, so that mails cannot pile up")
        return
    end
    local friends = ownFriends()
    local fp = fingerprint(friends)
    local now = os.time()
    local sentTo, skipped, failed = 0, 0, 0
    for _, id in ipairs(SEND_TO) do
        local c = store.get("contact:" .. id) or {}
        noteDelivery(id, c, waiting)
        local due, reason
        if waiting[id] then
            due, reason = false, ("our list from %s still waits in the outbox for its confirmation:"
                .. " the partner is offline, or mail between us does not get through"):format(stamp(waiting[id]))
        elseif not c.time then
            due, reason = true, "first list"
        elseif c.fingerprint ~= fp then
            due, reason = true, "friend list changed"
        elseif now - c.time >= RESEND_SECONDS then
            due, reason = true, "periodic resend due"
        else
            due, reason = false, ("no change, sent %s ago, next resend in %s")
                :format(duration(now - c.time), duration(RESEND_SECONDS - (now - c.time)))
        end
        local p = store.get("partner:" .. id) or {}
        reason = reason .. "; " .. partnerState(p, c)
        if not due then
            skipped = skipped + 1
            print(("  -- %s: skip (%s)"):format(id, reason))
        else
            local body = jsonapi.encode({ syncfriends = PROTOCOL, type = "list", sent = now,
                got = p.sent or 0, friends = friends })
            local n, err = mail.sendMail(SEND_AS, id, SUBJECT, body)
            if n >= 1 and not err then
                store.set("contact:" .. id, { time = now, fingerprint = fp })
                sentTo = sentTo + 1
                print(("  -> %s: SENT %d bytes (%s)"):format(id, #body, reason))
            else
                -- Only local problems end up here, e.g. SEND_AS is not an own
                -- identity, or identities are still loading right after start.
                failed = failed + 1
                print(("  !! %s: NOT SENT (%s), next run tries again (%s)"):format(id, err or "?", reason))
            end
        end
        if p.lagging then warnLagging(id) end
    end
    print(("summary: sent to %d partner(s), skipped %d%s"):format(sentTo, skipped,
        failed > 0 and (", %d FAILED"):format(failed) or ""))
end

-- Applies a partner's list. Prints every action and a count summary. Returns
-- the partner's PGP ids (to notice removals next time).
local function applyList(message, previous)
    local mine = {}
    for _, ssl in ipairs(peers.getFriendList() or {}) do mine[ssl] = true end
    local ownPgp, ownSsl = peers.getGPGOwnId(), peers.getOwnId()

    local added, known, failed = 0, 0, 0
    local now = {}
    for _, f in ipairs(message.friends or {}) do
        now[f.pgpId] = true
        if f.pgpId ~= ownPgp then
            for _, l in ipairs(f.locations or {}) do
                if l.sslId == ownSsl then
                    -- our own location: nothing to do
                elseif mine[l.sslId] then
                    known = known + 1
                elseif act(("add %s (%s / %s)"):format(l.sslId, f.name, l.name), peers.acceptInvite, l.invite) then
                    added = added + 1
                else
                    failed = failed + 1
                end
            end
        end
    end

    local removed = 0
    if REMOVE_FRIENDS then
        for _, pgp in ipairs(previous.pgpIds or {}) do
            if not now[pgp] and pgp ~= ownPgp and peers.isGPGAccepted(pgp) then
                if act(("remove %s (%s)"):format(pgp, peers.getGPGName(pgp) or "?"), peers.removeFriend, pgp) then
                    removed = removed + 1
                else
                    failed = failed + 1
                end
            end
        end
    end
    print(("applied: %d location(s) added, %d already known, %d removed, %d FAILED%s%s")
        :format(added, known, removed, failed,
            REMOVE_FRIENDS and "" or " (REMOVE_FRIENDS off)",
            dryRun and " -- DRY_RUN: only logged, nothing changed" or ""))
    local pgpIds = {}
    for pgp in pairs(now) do pgpIds[#pgpIds + 1] = pgp end
    table.sort(pgpIds)
    return pgpIds
end

-- Checks and applies one message (decoded JSON) from `from`.
-- RetroShare authenticates the sender before a mail arrives (distant mail: the
-- author's signature is checked by GxsTrans/GRouter), so `from` can be trusted;
-- it must be an identity (not a node) listed in ACCEPT_FROM.
local function handle(from, fromIdentity, message)
    if not fromIdentity then print("ignored: sender " .. from .. " is not an identity") return end
    if not contains(ACCEPT_FROM, from) then print("ignored: sender " .. from .. " is not in ACCEPT_FROM") return end
    if type(message) ~= "table" then print("ignored: unknown format") return end
    if message.syncfriends ~= PROTOCOL then
        print(("ignored: protocol %s, this version speaks %d: update SyncFriends on both nodes")
            :format(tostring(message.syncfriends), PROTOCOL))
        return
    end
    local sent = math.tointeger(message.sent)
    if message.type ~= "list" or not sent then print("ignored: not a list") return end
    local got = math.tointeger(message.got) or 0

    local previous = store.get("partner:" .. from) or {}
    print(("from %s: list written %s, it has our list from %s"):format(from, stamp(sent),
        got > 0 and stamp(got) or "(none)"))
    -- Duplicates (RetroShare resends) and lists overtaken by newer ones.
    if previous.sent and sent <= previous.sent then
        print(("ignored: not newer than the list applied before (%s)"):format(stamp(previous.sent)))
        return
    end

    -- Lagging: our current list was confirmed well before the partner wrote
    -- this one, yet it does not have it.
    local lagging = false
    if contains(SEND_TO, from) then
        local c = store.get("contact:" .. from) or {}
        noteDelivery(from, c, waitingLists())
        lagging = c.time ~= nil and c.deliveredAt ~= nil and got < c.time and sent > c.deliveredAt + GRACE
        if lagging then warnLagging(from) end
    end

    local pgpIds = applyList(message, previous)
    store.set("partner:" .. from, { sent = sent, time = os.time(), pgpIds = pgpIds, got = got, lagging = lagging })
end

local function onMail(msgId)
    local m = mail.getMessage(msgId)
    if not m or m.title ~= SUBJECT then return end -- not ours: leave it alone
    local json = m.body:match("%b{}") -- tolerate HTML around the JSON
    local message = json and jsonapi.decode(json)
    handle(m.from, m.fromType == "identity", message)
    -- Also in DRY_RUN: a processed SyncFriends mail is not handled again.
    print((mail.trashMessage(msgId) and "" or "FAILED: ") .. "move mail " .. msgId .. " to trash")
end

-- Entry point ------------------------------------------------------------------
local mode = dryRun and "DRY_RUN ON (friend add/remove only logged; mails are still sent)" or "LIVE"
if args and args.selftest then
    -- Test run with simulated args (always read-only): only shows what would happen.
    dryRun = true
    print("SyncFriends | selftest: read-only, nothing is sent or changed")
    local t = args.selftest
    handle(t.from or ACCEPT_FROM[1], (t.fromType or "identity") == "identity", t.message)
elseif args and args.msgId then
    print(("SyncFriends | incoming mail %s | %s"):format(tostring(args.msgId), mode))
    onMail(args.msgId)
else
    print(("SyncFriends | checking %d partner(s) | %s"):format(#SEND_TO, mode))
    sendList() -- startup, timer, friends_changed: send where due
end
