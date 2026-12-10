-- Static scan of the game's LuaJIT 2.0 bytecode: which love.* fields it reads, with counts and first file:line.
-- Tracks registers per function through GGET "love" / TGETS / MOV, and upvalues by name (a module-level
-- `local G = love.graphics` seen through UGET in closures). Approximate (no control flow), good enough to plan stubs.
-- Usage: luajit tools/love_api_scan.lua build/game
local jutil = require("jit.util")
local vmdef = require("jit.vmdef")
local bit = require("bit")
local band, shr = bit.band, bit.rshift

local root = assert(arg[1], "usage: love_api_scan.lua GAMEDIR")
local opnames = {}
for i = 0, #vmdef.bcnames / 6 - 1 do opnames[i] = vmdef.bcnames:sub(i * 6 + 1, i * 6 + 6):gsub(" ", "") end

local counts, where = {}, {}
local function record(sym, file, line)
  counts[sym] = (counts[sym] or 0) + 1
  if not where[sym] then where[sym] = file .. ":" .. tostring(line) end
end

local function scan(fn, file, uvsyms)
  local info = jutil.funcinfo(fn)
  local reg, localsyms = {}, {}
  local pc = 1
  while true do
    local ins = jutil.funcbc(fn, pc)
    if not ins then break end
    local op = opnames[band(ins, 0xff)]
    local a, c, b, d = band(shr(ins, 8), 0xff), band(shr(ins, 16), 0xff), shr(ins, 24), shr(ins, 16)
    local line = jutil.funcinfo(fn, pc).currentline
    if op == "GGET" then
      local k = jutil.funck(fn, -d - 1)
      reg[a] = (k == "love") and "love" or nil
    elseif op == "TGETS" then
      local base, k = reg[b], jutil.funck(fn, -c - 1)
      if base and type(k) == "string" then
        local s = base .. "." .. k
        if base ~= "love" or true then record(s, file, line) end
        reg[a] = s
      else
        reg[a] = nil
      end
    elseif op == "MOV" then
      reg[a] = reg[d]
    elseif op == "UGET" then
      local name = jutil.funcuvname(fn, d)
      reg[a] = name and uvsyms[name] or nil
    elseif op == "KSTR" or op == "KNUM" or op == "KSHORT" or op == "KPRI" or op == "KNIL" or op == "TGETV"
        or op == "TGETB" or op == "FNEW" or op == "TNEW" or op == "TDUP" or op == "CAT" then
      reg[a] = nil
    end
    -- remember which registers hold love.* values at this point, for closures created below
    if op == "FNEW" then
      local child = jutil.funck(fn, -d - 1)
      local syms = setmetatable({}, { __index = uvsyms })
      -- upvalue names of the child map to our locals; we only know register contents, so
      -- give the child every symbol we hold, keyed by the child's upvalue names in order
      local ci = jutil.funcinfo(child)
      for i = 0, (ci.upvalues or 0) - 1 do
        local uv = jutil.funcuvname(child, i)
        if uv then
          for _, s in pairs(reg) do
            if localsyms[uv] == s then syms[uv] = s end
          end
          if localsyms[uv] then syms[uv] = localsyms[uv] end
        end
      end
      scan(child, file, syms)
    end
    -- heuristic local naming: a love.* value stored in a register that stays live is often a named local;
    -- record it under every upvalue name a later closure uses (resolved at FNEW above)
    if reg[a] and (op == "TGETS" or op == "MOV" or op == "GGET") then
      localsyms[#localsyms + 1] = reg[a]
    end
    pc = pc + 1
  end
  -- second chance for module-level aliases: names of locals are not in jit.util, so match common alias names
end

local function walk(dir, rel)
  local p = io.popen('find "' .. dir .. '" -name "*.lua" | sort')
  for path in p:lines() do
    local fn = loadfile(path)
    if fn then scan(fn, path:sub(#dir + 2), {}) end
  end
  p:close()
end

walk(root, "")
local keys = {}
for k in pairs(counts) do keys[#keys + 1] = k end
table.sort(keys)
for _, k in ipairs(keys) do print(string.format("%-45s %5d  %s", k, counts[k], where[k])) end
