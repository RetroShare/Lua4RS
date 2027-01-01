-- expect-error: execution time limit
-- Few Lua instructions, slow calls: the time limit must also be checked per call
for i = 1, 60 do selftest.slow() end
