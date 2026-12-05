-- mode: write
-- expect-error: io is only available to Trusted scripts
-- Errors from things only trusted scripts have get a hint on approving.
local f = io.open("x", "r")
