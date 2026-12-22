#include <retroshare/rsfiles.h>
#include <retroshare/rsturtle.h>

#include "LuaCore.h"
#include "LuaToRS.h"

extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}

extern "C" {

    // only words for now

    int file_turtleSearch(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TSTRING);

        const std::string words = luaL_checkstring(L, 1);
        TurtleRequestId id = rsFiles->turtleSearch(words);

        lua_pushnumber(L, id);
        return 1;
    }

    int file_fileRequest(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TSTRING);
        luaL_checktype(L, 2, LUA_TSTRING);
        luaL_checktype(L, 3, LUA_TNUMBER);

        const std::string fileName = luaL_checkstring(L, 1);
        const RsFileHash fileHash = RsFileHash(luaL_checkstring(L, 2));
        const uint64_t fileSize = luaL_checknumber(L, 3);

        std::list<RsPeerId> srcIds;
        const bool ok = rsFiles->FileRequest(fileName, fileHash, fileSize, "", RS_FILE_REQ_ANONYMOUS_ROUTING, srcIds);

        lua_pushboolean(L, (int)ok);
        return 1;
    }

    int file_setDownloadDirectory(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TSTRING);

        const std::string path = luaL_checkstring(L, 1);

        rsFiles->setDownloadDirectory(path);

        return 0;
    }

    int file_setPartialsDirectory(lua_State *L)
    {
        luaL_checktype(L, 1, LUA_TSTRING);

        const std::string path = luaL_checkstring(L, 1);

        rsFiles->setPartialsDirectory(path);

        return 0;
    }

    int file_getDownloadDirectory(lua_State *L)
    {

        const std::string path = rsFiles->getDownloadDirectory();

        lua_pushstring(L, path.c_str());
        return 1;
    }

    int file_getPartialsDirectory(lua_State *L)
    {

        const std::string path = rsFiles->getPartialsDirectory();

        lua_pushstring(L, path.c_str());
        return 1;
    }
}

// ---------------------------------------------------------------------------
// Downloads and uploads

#include "LuaToRSIds.h"

namespace {
const char* transferState(uint32_t state)
{
    switch(state)
    {
    case FT_STATE_FAILED:        return "failed";
    case FT_STATE_OKAY:          return "okay";
    case FT_STATE_WAITING:       return "waiting";
    case FT_STATE_DOWNLOADING:   return "downloading";
    case FT_STATE_COMPLETE:      return "complete";
    case FT_STATE_QUEUED:        return "queued";
    case FT_STATE_PAUSED:        return "paused";
    case FT_STATE_CHECKING_HASH: return "checking";
    default:                     return "unknown";
    }
}

const char* speedName(DwlSpeed speed)
{
    switch(speed)
    {
    case SPEED_LOW:  return "low";
    case SPEED_HIGH: return "high";
    default:         return "normal";
    }
}

// One transfer as a table. peers: the friends (or anonymous tunnels) it goes to or comes from.
// No bytes per peer: TransferInfo::transfered is only the offset of the last request.
void pushTransfer(lua_State* L, const FileInfo& info, bool download)
{
    lua_createtable(L, 0, download ? 9 : 6);
    const std::string hash = info.hash.toStdString();
    lua_pushlstring(L, hash.data(), hash.size());             lua_setfield(L, -2, "hash");
    lua_pushlstring(L, info.fname.data(), info.fname.size()); lua_setfield(L, -2, "name");
    lua_pushinteger(L, lua_Integer(info.size));               lua_setfield(L, -2, "size");
    lua_pushnumber(L, info.tfRate);                           lua_setfield(L, -2, "rate");
    if(download)
    {
        lua_pushinteger(L, lua_Integer(info.transfered));     lua_setfield(L, -2, "done");
        lua_pushstring(L, transferState(info.downloadStatus)); lua_setfield(L, -2, "state");
        lua_pushinteger(L, lua_Integer(info.queue_position)); lua_setfield(L, -2, "queuePosition");
        lua_pushstring(L, speedName(info.priority));          lua_setfield(L, -2, "priority");
    }
    lua_createtable(L, int(info.peers.size()), 0);
    int i = 1;
    for(const TransferInfo& peer : info.peers)
    {
        lua_createtable(L, 0, 3);
        const std::string id = peer.peerId.toStdString();
        lua_pushlstring(L, id.data(), id.size());             lua_setfield(L, -2, "id");
        lua_pushnumber(L, peer.tfRate);                       lua_setfield(L, -2, "rate");
        lua_pushstring(L, transferState(uint32_t(peer.status))); lua_setfield(L, -2, "state");
        lua_rawseti(L, -2, i++);
    }
    lua_setfield(L, -2, "peers");
}

int pushTransfers(lua_State* L, bool download)
{
    std::list<RsFileHash> hashes;
    if(download) rsFiles->FileDownloads(hashes);
    else if(!rsFiles->FileUploads(hashes)) hashes.clear();
    lua_createtable(L, int(hashes.size()), 0);
    int i = 1;
    for(const RsFileHash& hash : hashes)
    {
        FileInfo info;
        if(!rsFiles->FileDetails(hash, download ? RS_FILE_HINTS_DOWNLOAD : RS_FILE_HINTS_UPLOAD, info)) continue;
        // FileUploads also lists files nobody is reading right now; the GUI skips them too
        if(!download && info.peers.empty()) continue;
        pushTransfer(L, info, download);
        lua_rawseti(L, -2, i++);
    }
    return 1;
}
}

extern "C" {

    // files.getDownloads() -> array of { hash, name, size, done, rate, state, queuePosition, priority, peers }
    int file_getDownloads(lua_State* L) { return pushTransfers(L, true); }

    // files.getUploads() -> array of { hash, name, size, rate, peers }
    int file_getUploads(lua_State* L) { return pushTransfers(L, false); }

    // files.getDownload("FILE_HASH") -> one download as in getDownloads, nil if there is none
    int file_getDownload(lua_State* L)
    {
        RsFileHash hash;
        if(!luaIdArg(L, 1, hash)) return luaL_argerror(L, 1, "invalid file hash");
        {
            FileInfo info;
            if(rsFiles->FileDetails(hash, RS_FILE_HINTS_DOWNLOAD, info)) pushTransfer(L, info, true);
            else lua_pushnil(L);
        }
        return 1;
    }

    // files.pauseDownload("FILE_HASH"), files.resumeDownload("FILE_HASH") -> true on success
    int file_pauseDownload(lua_State* L)
    {
        RsFileHash hash;
        if(!luaIdArg(L, 1, hash)) return luaL_argerror(L, 1, "invalid file hash");
        lua_pushboolean(L, rsFiles->FileControl(hash, RS_FILE_CTRL_PAUSE));
        return 1;
    }

    int file_resumeDownload(lua_State* L)
    {
        RsFileHash hash;
        if(!luaIdArg(L, 1, hash)) return luaL_argerror(L, 1, "invalid file hash");
        lua_pushboolean(L, rsFiles->FileControl(hash, RS_FILE_CTRL_START));
        return 1;
    }

    // files.cancelDownload("FILE_HASH") -> true on success; the partial file is deleted
    int file_cancelDownload(lua_State* L)
    {
        RsFileHash hash;
        if(!luaIdArg(L, 1, hash)) return luaL_argerror(L, 1, "invalid file hash");
        lua_pushboolean(L, rsFiles->FileCancel(hash));
        return 1;
    }
}

// TODO: not bound yet, possibly useful (see retroshare/rsfiles.h):
//   read:  getSharedDirStatistics, getCumulativeUploadAll/Num, getCumulativeUpload
//   write: FileClearCompleted, changeQueuePosition, changeDownloadSpeed (priority),
//          FileControl(RS_FILE_CTRL_FORCE_CHECK)
