Lua4RS scripts
==============

All scripts in `ready/`, `charts/`, `examples/` and `trusted/` are compiled into the
plugin and listed under *Example* in the Lua4RS window, one submenu per folder
(`scripts.qrc`). Choosing one opens it as a new script; save it to keep it.
Only `charts/` and `examples/` are also installed into a new profile (once).

A script opened from the menu is a new script of your own: it runs and is
saved with *write* access like anything you create in the editor. Scripts in
`trusted/` need an explicit approval as *trusted* after saving. The copies installed
into a new profile are not approved: they run read-only until you approve
them. Scripts that need *write* access print an "access denied" message or
only show what they would do until then.

| Folder | Menu | Content |
|---|---|---|
| `ready/` | Ready to use | Maintained scripts for everyday use. Check the settings at the top, then approve them. |
| `charts/` | Charts | Scripts that draw a chart in the Canvas tab. All run read-only. |
| `examples/` | Examples | Small scripts that show how Lua4RS works. Each one runs as it is. |
| `trusted/` | Trusted only | Scripts that run shell commands or use the JSON API: they only work as `trusted`. |
| `jsonapi/` | – | Scripts for the standalone JSON API runner. See [JSON_API.md](../JSON_API.md). |

Each script says at the top how to run it. Where it needs an event (a chat
message, a mail), it names that trigger; otherwise it suggests a timer or
clicking Run. Do not add more triggers than that: each one is another run.
`-- @trigger` lines say the same in a fixed format: click the icon next to the
line number to set that trigger up, then save (see
[Suggested triggers](../docs/lua-api.md#suggested-triggers)).

Function and event reference: [docs/lua-api.md](../docs/lua-api.md).

## ready/

| Script | What it does | Access |
|---|---|---|
| `autoPermissions.lua` | Sets which friends may use which service (files, chat, forums, ...) by rules: id, group, hidden node, address, profile or location name. Unmatched friends get the defaults. Starts with `DRY_RUN = true` | write |
| `buryTheDead.lua` | Moves friends offline for 30+ days into the group `Graveyard`, and back out when they connect again | write |
| `syncFriends.lua` | Keeps the friend lists of your own nodes in sync via RetroShare mail (see below). Starts with `DRY_RUN = true` | write |
| `updateCheck.lua` | Asks GitHub whether there is a newer RetroShare (a new release, or new commits for builds from git) or newer plugins (Lua4RS and 10 others, see the list at the top). More can be added there | write |

### syncFriends.lua

Each node mails its **complete** friend list (a short invite for each
location) as JSON to the identities in `SEND_TO`, so late or duplicate mails
do no harm. Lists from identities in `ACCEPT_FROM` are applied: missing
friends are added and, with `REMOVE_FRIENDS = true`, friends the partner
removed are removed. Processed sync mails are moved to the trash; other mail
is not touched. A list is sent when the friend list changed and at least once
a day, but never while the previous one to that partner still waits in the
outbox: a partner that is offline for weeks finds one mail, and gets it as soon
as it is back. Each list also names the newest list the sender got from its
recipient, so the log can warn about a partner that confirms our mail but does
not process it. Both nodes need the same version (protocol 2).

1. Set `SEND_AS`, `SEND_TO` and `ACCEPT_FROM` to real identity ids. With the
   placeholders nothing is sent and every incoming list is ignored.
2. Approve it as *Write*: it reads mail and invites and changes your friends.
3. Triggers: the event "A mail arrives", and a timer (e.g. every hour).
4. Check the log while `DRY_RUN` is enabled, then set it to `false`.

A test run with `args.selftest = { from = ..., fromType = ..., message = ... }`
simulates a received list. It is always read-only and never sends mail.

## charts/

All of them draw in the Canvas tab (right-click there copies the chart) and
print the numbers as a list. They run read-only.

| Script | What it draws |
|---|---|
| `canvasDemo.lua` | Bar and pie chart from made-up data: a starting point for your own charts |
| `friendsVersionOverview.lua` | Pie chart of the RetroShare versions your friends report, kept in the store |
| `ipOverview.lua` | Your friends by network (clearnet, Tor, I2P), and the connections right now by IPv4 and IPv6 (TCP or UDP), Tor and I2P, incoming and outgoing |
| `lastSeen.lua` | Bar chart of when your friends were last online; lists those gone for over six months |
| `onlineHistory.lua` | Heatmap of when your friends are online, by weekday and hour (needs a timer, kept in the store) |
| `trafficHistory.lua` | Traffic received and sent per day over 30 days, and the friends with the most traffic (needs a timer, kept in the store) |

## examples/

| Script | What it does | Access |
|---|---|---|
| `offlineChecker.lua` | Lists friend locations offline for 14+ days | read-only |
| `chatBot.lua` | Answers chat messages by simple rules (event: chat message) | write |
| `discOverviewBot.lua` | Answers `!versions` in a chat with your friends' versions (event: chat message) | write |
| `simpleDownloadBot.lua` | Starts downloads requested in chat by allowed friends (event: chat message) | write |
| `speedControl.lua` | Lowers bandwidth limits during the day (timer) | write |

## trusted/

| Script | What it does |
|---|---|
| `chatWrapper.lua` | Runs a local command and sends its output to a chat |
| `resetPermissions.lua` | Resets all service permissions to the defaults (JSON API) |
| `servicePermission.lua` | Blocks services during set hours each day (JSON API, timer) |

The two permission scripts need RetroShare's development service-control
endpoints. For rule-based permissions without the JSON API, see
`ready/autoPermissions.lua`.

## jsonapi/

| Script | What it does |
|---|---|
| `jsonapi-friends.lua` | Minimal JSON API example: list friends |
| `jsonapi-events.lua` | Prints RetroShare events (`jsonapi.subscribe`, runner only) |
| `login.lua` | Lists profiles, logs in or shuts down a RetroShare service (runner only) |
