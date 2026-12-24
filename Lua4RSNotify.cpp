#include <retroshare/rsidentity.h>
#include <retroshare/rsstatus.h>
#include <retroshare/rschats.h>
#include <retroshare/rspeers.h>
#include <retroshare/rsgossipdiscovery.h>
#include <retroshare/rsmail.h>
#include <stdexcept>

#include "Lua4RSNotify.h"
#include "Lua/LuaCore.h"
#include "Lua/LuaEvent.h"
#include "interface/L4RInterface.h"

#include "helper.h"

namespace {
// Values formerly defined in rsnotify.h, retained for Lua event parameters.
constexpr int LegacyNeighbours = 1;
constexpr int LegacyLocalDirectories = 9;
constexpr int LegacyFriendDirectories = 10;
constexpr int LegacyModified = 2;
constexpr int LegacyAdded = 4;
constexpr int LegacyDeleted = 8;
}

Lua4RSNotify::Lua4RSNotify()
{
}

Lua4RSNotify::~Lua4RSNotify()
{
    stop();
}

void Lua4RSNotify::start()
{
    if(_handlerId) return;
    if(!rsEvents) throw std::runtime_error("Lua4RS: event service unavailable");
    const auto error = rsEvents->registerEventsHandler(
        [this](std::shared_ptr<const RsEvent> event) { handleEvent(event); },
        _handlerId);
    if(error) throw std::runtime_error("Lua4RS: " + error.message());
}

void Lua4RSNotify::stop()
{
    if(_handlerId && rsEvents)
        rsEvents->unregisterEventsHandler(_handlerId);
    _handlerId = 0;
}

// TODO: events not passed on yet (retroshare/rsevents.h), possibly useful:
//   GXS_FORUMS/GXS_CHANNELS/GXS_POSTED (new posts), BROADCAST_DISCOVERY (node in
//   the local network), RsFriendListEvent NODE_TIME_SHIFT (a friend's clock is off)
//   and NODE_REPORTS_WRONG_IP. New events need an entry in Lua/LuaEventCatalog.h.
void Lua4RSNotify::handleEvent(std::shared_ptr<const RsEvent> event)
{
    if(auto chat = std::dynamic_pointer_cast<const RsChatServiceEvent>(event))
    {
        if(chat->mEventCode == RsChatServiceEventCode::CHAT_MESSAGE_RECEIVED)
            notifyChatMessage(chat->mMsg);
    }
    else if(auto lobby = std::dynamic_pointer_cast<const RsChatLobbyEvent>(event))
    {
        // Preserve the legacy event numbers exposed to Lua scripts.
        uint32_t code = 0;
        switch(lobby->mEventCode)
        {
        case RsChatLobbyEventCode::CHAT_LOBBY_EVENT_PEER_LEFT: code = RS_CHAT_LOBBY_EVENT_PEER_LEFT; break;
        case RsChatLobbyEventCode::CHAT_LOBBY_EVENT_PEER_STATUS: code = RS_CHAT_LOBBY_EVENT_PEER_STATUS; break;
        case RsChatLobbyEventCode::CHAT_LOBBY_EVENT_PEER_JOINED: code = RS_CHAT_LOBBY_EVENT_PEER_JOINED; break;
        case RsChatLobbyEventCode::CHAT_LOBBY_EVENT_PEER_CHANGE_NICKNAME: code = RS_CHAT_LOBBY_EVENT_PEER_CHANGE_NICKNAME; break;
        case RsChatLobbyEventCode::CHAT_LOBBY_EVENT_KEEP_ALIVE: code = RS_CHAT_LOBBY_EVENT_KEEP_ALIVE; break;
        default: break;
        }
        if(code) notifyChatLobbyEvent(lobby->mLobbyId, code, lobby->mGxsId, lobby->mStr);
    }
    else if(auto peer = std::dynamic_pointer_cast<const RsFriendListEvent>(event))
    {
        switch(peer->mEventCode)
        {
        case RsFriendListEventCode::NODE_STATUS_CHANGED:
            notifyPeerStatusChanged(peer->mSslId.toStdString(), static_cast<uint32_t>(peer->mStatus));
            // No extra "any status changed" event: it duplicated the one above.
            break;
        case RsFriendListEventCode::NODE_STATE_STRING_CHANGED:
            notifyCustomState(peer->mSslId.toStdString(), peer->mStateString);
            break;
        case RsFriendListEventCode::NODE_ADDED:
        case RsFriendListEventCode::PROFILE_ADDED:
            notifyListChange(LegacyNeighbours, LegacyAdded);
            break;
        case RsFriendListEventCode::NODE_REMOVED:
        case RsFriendListEventCode::PROFILE_REMOVED:
            notifyListChange(LegacyNeighbours, LegacyDeleted);
            break;
        default: break;
        }
    }
    else if(auto shared = std::dynamic_pointer_cast<const RsSharedDirectoriesEvent>(event))
    {
        switch(shared->mEventCode)
        {
        case RsSharedDirectoriesEventCode::HASHING_PROCESS_STARTED:
            notifyHashingInfo(1, shared->mFilePath); break;
        case RsSharedDirectoriesEventCode::HASHING_PROCESS_FINISHED:
            notifyHashingInfo(2, shared->mFilePath); break;
        case RsSharedDirectoriesEventCode::HASHING_FILE:
            notifyHashingInfo(3, shared->mFilePath); break;
        case RsSharedDirectoriesEventCode::SAVING_FILE_INDEX:
            notifyHashingInfo(4, shared->mFilePath); break;
        case RsSharedDirectoriesEventCode::OWN_DIR_LIST_PROCESSING:
            notifyListPreChange(LegacyLocalDirectories, LegacyModified); break;
        case RsSharedDirectoriesEventCode::OWN_DIR_LIST_UPDATED:
            notifyListChange(LegacyLocalDirectories, LegacyModified); break;
        case RsSharedDirectoriesEventCode::FRIEND_DIR_LIST_UPDATED:
            notifyListChange(LegacyFriendDirectories, LegacyModified); break;
        default: break;
        }
    }
    else if(auto file = std::dynamic_pointer_cast<const RsFileTransferEvent>(event))
    {
        if(file->mFileTransferEventCode == RsFileTransferEventCode::DOWNLOAD_COMPLETE)
            notifyDownloadComplete(file->mHash.toStdString());
        else if(file->mFileTransferEventCode == RsFileTransferEventCode::NEW_DISTANT_SEARCH_RESULTS)
            notifyTurtleSearchResult(file->mRequestId, file->mResults);
    }
    else if(auto system = std::dynamic_pointer_cast<const RsSystemEvent>(event))
    {
        if(system->mEventCode == RsSystemEventCode::DISK_SPACE_ERROR)
            notifyDiskFull(system->mDiskErrorLocation, system->mDiskErrorSizeLimit);
    }
    else if(auto auth = std::dynamic_pointer_cast<const RsAuthSslConnectionAutenticationEvent>(event))
        notifyConnectionFailed(*auth); // RetroShare only reports failures
    else if(auto net = std::dynamic_pointer_cast<const RsNetworkEvent>(event))
        notifyAddressChanged(*net);
    else if(auto mail = std::dynamic_pointer_cast<const RsMailStatusEvent>(event))
    {
        // One Lua event per mail; scripts read it with mail.getMessage (sensitive).
        unsigned id = 0;
        switch(mail->mMailStatusEventCode)
        {
        case RsMailStatusEventCode::NEW_MESSAGE:     id = L4R_MAIL_RECEIVED; break;
        case RsMailStatusEventCode::MESSAGE_SENT:    id = L4R_MAIL_SENT; break;
        case RsMailStatusEventCode::MESSAGE_REMOVED: id = L4R_MAIL_DELETED; break;
        default: break;
        }
        if(id)
            for(const auto& msgId : mail->mChangedMsgIds)
            {
                struct LuaEvent *e = new LuaEvent();
                e->eventId = id;
                e->timeStamp = QDateTime::currentDateTime();
                e->dataParm->setValue("strmsgId", QString::fromStdString(msgId));
                L4R::L4RConfig->getCore()->processEvent(e);
            }
    }
    else if(auto discovery = std::dynamic_pointer_cast<const RsGossipDiscoveryEvent>(event))
    {
        if(discovery->mGossipDiscoveryEventType == RsGossipDiscoveryEventType::DISCOVERY_INFO_RECEIVED)
            notifyDiscInfoChanged();
    }
}

void Lua4RSNotify::notifyListPreChange              (int list, int type)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_INFO_PEERLISTCHANGE_PRE;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("intlist", list);
    e->dataParm->setValue("inttype", type);

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyListChange                 (int list, int type)
{
    struct LuaEvent *e = new LuaEvent();
    // Friends and shared folder lists are separate events: folder lists change
    // every few seconds and would wake up every friend-list script.
    e->eventId = list == LegacyNeighbours ? L4R_INFO_PEERLISTCHANGE : L4R_INFO_SHAREDLISTCHANGE;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("intlist", list);
    e->dataParm->setValue("inttype", type);

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyChatMessage(const ChatMessage &msg)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_LOBBY_MESSAGERECEIVED;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strchatid", QString::fromUtf8(msg.chat_id.toStdString().c_str()));
    std::string msg2 = msg.msg;
    msg2 = stripHTMLTags(msg2);
    e->dataParm->setValue("strmsg", QString::fromUtf8(msg2.c_str()));
    // RetroShare reports our own sent messages with this event too (incoming = false).
    e->dataParm->setValue("booincoming", msg.incoming);

    // Sender, like gxsid/nick: a friend's node for private and broadcast chat,
    // our own node for messages we sent there. Empty in lobbies and distant chats,
    // where only the identity (gxsid) is known.
    RsPeerId sender;
    if(msg.chat_id.isBroadcast())
        sender = msg.broadcast_peer_id;
    else if(msg.chat_id.isPeerId()) // check first: toPeerId() warns on other chat types
        sender = msg.incoming ? msg.chat_id.toPeerId() : rsPeers->getOwnId();
    std::string nick;
    if(!sender.isNull())
    {
        e->dataParm->setValue("strpeerId", QString::fromUtf8(sender.toStdString().c_str()));
        nick = rsPeers->getPeerName(sender);
    }

    RsGxsId gxsid = msg.lobby_peer_gxs_id;
    if(msg.chat_id.isDistantChatId())
    {
        // chat_id is only the tunnel; unknown (empty sender) once the chat was closed
        DistantChatPeerInfo info;
        if(rsChats->getDistantChatStatus(msg.chat_id.toDistantChatId(), info))
            gxsid = msg.incoming ? info.to_id : info.own_id;
    }
    if(!gxsid.isNull())
    {
        RsIdentityDetails gxsIdDetails;
        rsIdentity->getIdDetails(gxsid, gxsIdDetails);
        nick = gxsIdDetails.mNickname;
    }
    // toStdString() of a null id is 32 zeros
    e->dataParm->setValue("strgxsid", gxsid.isNull() ? QString() : QString::fromUtf8(gxsid.toStdString().c_str()));
    e->dataParm->setValue("strnick", QString::fromUtf8(nick.c_str()));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyChatLobbyEvent             (uint64_t lobby_id, uint32_t event_type, const RsGxsId& nickname, const std::string& any_string)
{
    QVariant v = QVariant::fromValue<uint64_t>(lobby_id);
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_LOBBY_EVENT;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("u64lobbyId", v);
    e->dataParm->setValue("u32eventType", event_type);
    e->dataParm->setValue("strnickname", QString::fromUtf8(nickname.toStdString().c_str()));
    e->dataParm->setValue("stranyString", QString::fromUtf8(any_string.c_str()));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyCustomState                (const std::string& peer_id, const std::string& status_string)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_FRIEND_CUSTOM_STATE;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strpeerId", QString::fromUtf8(peer_id.c_str()));
    e->dataParm->setValue("strstatusString", QString::fromUtf8(status_string.c_str()));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyHashingInfo                (uint32_t type, const std::string& fileinfo)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_FILE_HASHING_DONE;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("u32type", type);
    e->dataParm->setValue("strfileInfo", QString::fromUtf8(fileinfo.c_str()));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyDiskFull                   (uint32_t location, uint32_t size_limit /* in MB */)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_INFO_DISK_FULL;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("u32location", location);
    e->dataParm->setValue("u32sizeLimit", size_limit);

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyPeerStatusChanged          (const std::string& peer_id, uint32_t status)
{
    struct LuaEvent *e = new LuaEvent();

    if(status == static_cast<uint32_t>(RsStatusValue::RS_STATUS_ONLINE))
        e->eventId = L4R_FRIEND_CAMEONLINE;
    else if(status == static_cast<uint32_t>(RsStatusValue::RS_STATUS_OFFLINE))
        e->eventId = L4R_FRIEND_WENTOFFLINE;
    else
        e->eventId = L4R_FRIEND_STATUS_CHANGED;

    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strpeerId", QString::fromUtf8(peer_id.c_str()));
    e->dataParm->setValue("u32status", status);

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyPeerStatusChangedSummary   ()
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_FRIEND_STATUS_CHANGED_MANY;
    e->timeStamp = QDateTime::currentDateTime();

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyDiscInfoChanged            ()
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_INFO_DISCOVERY_UPDATE;
    e->timeStamp = QDateTime::currentDateTime();

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyDownloadComplete           (const std::string& fileHash)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_FILE_DOWNLOADFINISHED;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strfileHash", QString::fromUtf8(fileHash.c_str()));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyTurtleSearchResult         (uint32_t search_id, const std::vector<TurtleFileInfoV2>& files)
{
    for (const TurtleFileInfoV2& file : files) {
        struct LuaEvent *e = new LuaEvent();

        e->eventId = L4R_FILE_SEARCHRESULT;
        e->timeStamp = QDateTime::currentDateTime();
        e->dataParm->setValue("u64searchId", search_id);
        e->dataParm->setValue("strhash", QString::fromStdString(file.fHash.toStdString()));
        e->dataParm->setValue("strname", QString::fromUtf8(file.fName.c_str()));
        e->dataParm->setValue("u64size", quint64(file.fSize));

        L4R::L4RConfig->getCore()->processEvent(e);
    }

}

namespace {
const char* authFailure(RsAuthSslError error)
{
    switch(error)
    {
    case RsAuthSslError::MISSING_AUTHENTICATION_INFO:     return "missing_auth_info";
    case RsAuthSslError::PGP_SIGNATURE_VALIDATION_FAILED: return "bad_signature";
    case RsAuthSslError::MISMATCHED_PGP_ID:               return "wrong_pgp_id";
    case RsAuthSslError::NO_CERTIFICATE_SUPPLIED:         return "no_certificate";
    case RsAuthSslError::NOT_A_FRIEND:                    return "not_a_friend";
    case RsAuthSslError::MISSING_CERTIFICATE:             return "missing_certificate";
    case RsAuthSslError::IP_IS_BLACKLISTED:               return "ip_banned";
    case RsAuthSslError::PEER_REFUSED_CONNECTION:         return "refused_by_peer";
    default:                                              return "unknown";
    }
}

QString fromUtf8(const std::string& text)
{
    return QString::fromUtf8(text.data(), int(text.size()));
}
}

void Lua4RSNotify::notifyConnectionFailed(const RsAuthSslConnectionAutenticationEvent& event)
{
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_NET_CONNECTION_FAILED;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strreason", QString::fromLatin1(authFailure(event.mErrorCode)));
    e->dataParm->setValue("strpeerId", event.mSslId.isNull() ? QString() : fromUtf8(event.mSslId.toStdString()));
    e->dataParm->setValue("strpgpId", event.mPgpId.isNull() ? QString() : fromUtf8(event.mPgpId.toStdString()));
    e->dataParm->setValue("strname", fromUtf8(event.mSslCn));
    // an empty RsUrl would still print as "://"
    e->dataParm->setValue("straddress", event.mLocator.host().empty() ? QString() : fromUtf8(event.mLocator.toString()));
    e->dataParm->setValue("strmessage", fromUtf8(event.mErrorMsg));

    L4R::L4RConfig->getCore()->processEvent(e);
}

void Lua4RSNotify::notifyAddressChanged(const RsNetworkEvent& event)
{
    // A changed DynDNS name comes as EXTERNAL_IP_UPDATED with only mDNS set
    // (p3PeerMgrIMPL::setDynDNS); DNS_UPDATED itself is not sent by RetroShare.
    const char* which;
    std::string address = event.mIPAddress;
    switch(event.mNetworkEventCode)
    {
    case RsNetworkEventCode::LOCAL_IP_UPDATED:    which = "local"; break;
    case RsNetworkEventCode::EXTERNAL_IP_UPDATED: which = "external"; break;
    case RsNetworkEventCode::DNS_UPDATED:         which = "dns"; break;
    default: return;
    }
    if(address.empty() && !event.mDNS.empty())
    {
        which = "dns";
        address = event.mDNS;
    }
    if(address.empty()) return;
    struct LuaEvent *e = new LuaEvent();
    e->eventId = L4R_NET_ADDRESS_CHANGED;
    e->timeStamp = QDateTime::currentDateTime();
    e->dataParm->setValue("strwhich", QString::fromLatin1(which));
    e->dataParm->setValue("straddress", fromUtf8(address));

    L4R::L4RConfig->getCore()->processEvent(e);
}
