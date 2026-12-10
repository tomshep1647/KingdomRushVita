-- Print the string constants of a bytecode file, per function with its first line (a reading aid; output stays in build/).
-- Usage: luajit tools/bcstrings.lua FILE.lua
local jutil = require("jit.util")
local function dump(fn, depth)
  local info = jutil.funcinfo(fn)
  local ks = {}
  local i = -1
  while true do
    local k = jutil.funck(fn, i)
    if k == nil then break end
    if type(k) == "string" then ks[#ks + 1] = k
    elseif type(k) == "proto" or type(k) == "function" then dump(k, depth + 1) end
    i = i - 1
  end
  print(string.rep("  ", depth) .. (info.source or "?") .. ":" .. tostring(info.linedefined) .. "  " .. table.concat(ks, " | "))
end
dump(assert(loadfile(arg[1])), 0)
