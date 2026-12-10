-- PC probe: the largest Lua tables reachable from the registry (a single huge table makes one GC propagate step long:
-- LuaJIT traverses a table in one go). KV_PROBE=tools/probe_bigtables.lua,SECONDS. Writes build/probe_bigtables.txt.
local seen, big = {}, {}
local reg = debug.getregistry()
local TS = __kv_tabsize
local function count(t)   -- allocated slots when klove offers __kv_tabsize (the collector walks all of them)
  if TS then local a, h = TS(t) return a + h end
  local n = 0 for _ in next, t do n = n + 1 end return n
end
local queue, qi = { { reg, 'REGISTRY' }, { _G, '_G' } }, 1
while qi <= #queue do
  local t, path = queue[qi][1], queue[qi][2]
  qi = qi + 1
  if not seen[t] then
    seen[t] = true
    local n = count(t)
    if n > 2000 then big[#big + 1] = { n, path } end
    local nk = 0
    for k, v in next, t do
      if type(v) == 'table' and not seen[v] then
        nk = nk + 1
        queue[#queue + 1] = { v, #path < 160 and (path .. '.' .. tostring(k)) or path }
      end
      if type(k) == 'table' and not seen[k] then queue[#queue + 1] = { k, path .. '[key]' } end
    end
    local mt = getmetatable(t)
    if type(mt) == 'table' and not seen[mt] then queue[#queue + 1] = { mt, path .. '<mt>' } end
  end
end
table.sort(big, function(a, b) return a[1] > b[1] end)
local out = { 'tables visited: ' .. qi - 1 }
for i = 1, math.min(25, #big) do out[#out + 1] = string.format('%8d  %s', big[i][1], big[i][2]) end
local f = io.open('build/probe_bigtables.txt', 'w') f:write(table.concat(out, '\n'), '\n') f:close()
