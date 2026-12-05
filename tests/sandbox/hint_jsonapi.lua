-- mode: write
-- expect-error: If this is jsonapi.call: it is only available to Trusted scripts
jsonapi.call("/rsPeers/getFriendList")
