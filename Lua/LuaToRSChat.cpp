#include <retroshare/rschats.h>
#include <retroshare/rspeers.h>

#include <algorithm>

#include "LuaToRSIds.h"

#include "LuaCore.h"
#include "LuaToRS.h"
#include "gui/CanvasWidget.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

namespace {
// Sends text to a chat; if it returns false with a reason, nothing was sent.
// RetroShare takes every unknown peer id for an offline friend and would keep
// the message in its queue for good.
bool sendToChat(const char* chatId, const std::string& text, const char*& reason)
{
    const ChatId id = ChatId(std::string(chatId));
    if(id.isPeerId() && !rsPeers->isFriend(id.toPeerId()))
    {
        reason = "not the chat id of a friend";
        return false;
    }
    return rsChats->sendChat(id, text);
}
}

extern "C" {
    // chat.sendChat(chatId, text) -> true; false; false and why if it was refused
    int chat_sendChat(lua_State* L)
    {
        // Check all arguments before creating C++ objects (Lua errors skip destructors).
        const char* chatId = luaL_checkstring(L, 1);
        const char* text = luaL_checkstring(L, 2);
        const char* reason = nullptr;
        const bool ok = sendToChat(chatId, text, reason);
        lua_pushboolean(L, ok);
        if(!reason) return 1;
        lua_pushstring(L, reason);
        return 2;
    }

    // chat.sendCanvas(chatId[, caption]) -> like sendChat; also false and why if the
    // picture does not fit into a message. Sends what the run has drawn so far.
    int chat_sendCanvas(lua_State* L)
    {
        const size_t maxCaption = 1000;
        const char* chatId = luaL_checkstring(L, 1);
        size_t length = 0;
        const char* caption = luaL_optlstring(L, 2, "", &length);
        if(length > maxCaption) return luaL_argerror(L, 2, "caption is longer than 1000 bytes");
        const LuaCanvas* canvas = LuaCanvas::from(L);
        if(canvas->drawing().commands.isEmpty())
            return luaL_error(L, "nothing to send: this run has not drawn anything yet (canvas.*)");
        bool ok = false;
        const char* reason = nullptr;
        {
            // Lobbies drop longer messages. Other chats have no limit, but the same
            // size keeps the picture readable and the traffic small there too.
            const int maxBytes = int(rsChats->getMaxMessageSecuritySize(RS_CHAT_TYPE_LOBBY));
            const QByteArray html = luaDrawingToChatHtml(canvas->drawing(), QString::fromUtf8(caption, int(length)), maxBytes);
            if(html.isEmpty()) reason = "the drawing has too much detail for a chat message";
            else ok = sendToChat(chatId, html.toStdString(), reason);
        }
        lua_pushboolean(L, ok);
        if(!reason) return 1;
        lua_pushstring(L, reason);
        return 2;
    }
}

// ---------------------------------------------------------------------------
// Chat lobbies. A lobby is given as its chat id ("L" and 16 hex digits, as in
// args.chatid of chat_message) or as the integer args.lobbyId of chat_lobby_event.

#include <retroshare/rsidentity.h>

namespace {
// Argument n as lobby id; false if it is neither. Raises no error itself.
bool lobbyArg(lua_State* L, int n, ChatLobbyId& id)
{
    if(lua_type(L, n) == LUA_TNUMBER)
    {
        if(!lua_isinteger(L, n)) return false;
        id = ChatLobbyId(lua_tointeger(L, n)); // same bits as the event's integer
        return true;
    }
    size_t length = 0;
    const char* text = lua_tolstring(L, n, &length);
    if(!text || length != 17 || text[0] != 'L') return false;
    id = 0;
    for(size_t i = 1; i < length; ++i)
    {
        const char c = text[i];
        int digit;
        if(c >= '0' && c <= '9') digit = c - '0';
        else if(c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else if(c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else return false;
        id = (id << 4) | ChatLobbyId(digit);
    }
    return true;
}

// Fields every lobby table has
void pushLobbyCommon(lua_State* L, ChatLobbyId id, const std::string& name, const std::string& topic,
                     ChatLobbyFlags flags, const std::set<RsPeerId>& friends)
{
    setString(L, "chatId", ChatId(id).toStdString());
    lua_pushinteger(L, lua_Integer(id));                                  lua_setfield(L, -2, "lobbyId");
    setString(L, "name", name);
    setString(L, "topic", topic);
    lua_pushboolean(L, bool(flags & RS_CHAT_LOBBY_FLAGS_PUBLIC));         lua_setfield(L, -2, "public");
    lua_pushboolean(L, bool(flags & RS_CHAT_LOBBY_FLAGS_PGP_SIGNED));     lua_setfield(L, -2, "pgpSigned");
    luaPushIdList(L, friends);                                            lua_setfield(L, -2, "friends");
}

// A joined lobby; with members, also the identities in it and when each was last seen
void pushJoinedLobby(lua_State* L, const ChatLobbyInfo& info, bool members)
{
    lua_createtable(L, 0, members ? 12 : 11);
    pushLobbyCommon(L, info.lobby_id, info.lobby_name, info.lobby_topic, info.lobby_flags, info.participating_friends);
    setString(L, "identity", info.gxs_id.toStdString());
    lua_pushboolean(L, rsChats->getLobbyAutoSubscribe(info.lobby_id));    lua_setfield(L, -2, "autoSubscribe");
    lua_pushinteger(L, lua_Integer(info.gxs_ids.size()));                 lua_setfield(L, -2, "participants");
    lua_pushinteger(L, lua_Integer(info.last_activity));                  lua_setfield(L, -2, "lastActivity");
    if(members)
    {
        lua_createtable(L, int(info.gxs_ids.size()), 0);
        int i = 1;
        for(const auto& member : info.gxs_ids)
        {
            lua_createtable(L, 0, 2);
            setString(L, "id", member.first.toStdString());
            lua_pushinteger(L, lua_Integer(member.second)); lua_setfield(L, -2, "lastSeen");
            lua_rawseti(L, -2, i++);
        }
        lua_setfield(L, -2, "members");
    }
}
}

extern "C" {

    // chat.getLobbies() -> array of the joined lobbies
    int chat_getLobbies(lua_State* L)
    {
        std::list<ChatLobbyId> ids;
        rsChats->getChatLobbyList(ids);
        lua_createtable(L, int(ids.size()), 0);
        int i = 1;
        for(const ChatLobbyId id : ids)
        {
            ChatLobbyInfo info;
            if(!rsChats->getChatLobbyInfo(id, info)) continue;
            pushJoinedLobby(L, info, false);
            lua_rawseti(L, -2, i++);
        }
        return 1;
    }

    // chat.getLobby(lobby) -> one joined lobby with its members, nil if not joined
    int chat_getLobby(lua_State* L)
    {
        ChatLobbyId id;
        if(!lobbyArg(L, 1, id)) return luaL_argerror(L, 1, "lobby chat id (\"L...\") or lobby id expected");
        {
            ChatLobbyInfo info;
            if(rsChats->getChatLobbyInfo(id, info)) pushJoinedLobby(L, info, true);
            else lua_pushnil(L);
        }
        return 1;
    }

    // chat.getNearbyLobbies() -> array of the public lobbies friends know of, joined or not
    int chat_getNearbyLobbies(lua_State* L)
    {
        std::vector<VisibleChatLobbyRecord> lobbies;
        rsChats->getListOfNearbyChatLobbies(lobbies);
        std::list<ChatLobbyId> joined;
        rsChats->getChatLobbyList(joined);
        lua_createtable(L, int(lobbies.size()), 0);
        int i = 1;
        for(const VisibleChatLobbyRecord& lobby : lobbies)
        {
            lua_createtable(L, 0, 10);
            pushLobbyCommon(L, lobby.lobby_id, lobby.lobby_name, lobby.lobby_topic, lobby.lobby_flags, lobby.participating_friends);
            lua_pushinteger(L, lua_Integer(lobby.total_number_of_peers)); lua_setfield(L, -2, "participants");
            lua_pushinteger(L, lua_Integer(lobby.last_report_time));      lua_setfield(L, -2, "lastReport");
            lua_pushboolean(L, std::find(joined.begin(), joined.end(), lobby.lobby_id) != joined.end());
            lua_setfield(L, -2, "joined");
            lua_rawseti(L, -2, i++);
        }
        return 1;
    }

    // chat.joinLobby(lobby[, "GXS_ID"]) -> true on success; one of the nearby lobbies,
    // with an own identity (default: the one set for lobbies). RetroShare also switches
    // auto-subscribe on, so it is joined again at startup (leaveLobby switches it off).
    int chat_joinLobby(lua_State* L)
    {
        ChatLobbyId id;
        if(!lobbyArg(L, 1, id)) return luaL_argerror(L, 1, "lobby chat id (\"L...\") or lobby id expected");
        RsGxsId identity;
        if(!lua_isnoneornil(L, 2) && !luaIdArg(L, 2, identity)) return luaL_argerror(L, 2, "invalid identity id");
        if(identity.isNull()) rsChats->getDefaultIdentityForChatLobby(identity);
        lua_pushboolean(L, !identity.isNull() && rsIdentity->isOwnId(identity) && rsChats->joinVisibleChatLobby(id, identity));
        return 1;
    }

    // chat.leaveLobby(lobby) -> true if it was joined. Like the GUI, also stops joining it
    // again at startup (auto-subscribe). An open lobby page in the GUI closes as well (checked).
    int chat_leaveLobby(lua_State* L)
    {
        ChatLobbyId id;
        if(!lobbyArg(L, 1, id)) return luaL_argerror(L, 1, "lobby chat id (\"L...\") or lobby id expected");
        bool joined;
        {
            ChatLobbyInfo info;
            joined = rsChats->getChatLobbyInfo(id, info);
        }
        if(joined)
        {
            rsChats->unsubscribeChatLobby(id);
            if(rsChats->getLobbyAutoSubscribe(id)) rsChats->setLobbyAutoSubscribe(id, false);
        }
        lua_pushboolean(L, joined);
        return 1;
    }
}

// TODO: not bound yet, possibly useful (see retroshare/rschats.h, rshistory.h):
//   lobbies, write: setLobbyAutoSubscribe, invitePeerToLobby, accept/denyLobbyInvite,
//                   createChatLobby, setIdentityForChatLobby
//   rsHistory->getMessages: chat history, sensitive like mail
