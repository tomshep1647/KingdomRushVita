-- PC probe (KV_PROBE=tools/probe_mc.lua,40): which middleclass classes have a custom __index, so every method
-- lookup on their instances goes through middleclass's function wrapper (middleclass.lua:35). Output: build/probe_mc.txt
local seen, classes = {}, {}
local function scan(t, depth)
  if type(t) ~= 'table' or seen[t] or depth > 4 then return end
  seen[t] = true
  if rawget(t, '__instanceDict') and rawget(t, 'name') then classes[t] = true end
  for k, v in next, t do
    if type(v) == 'table' then scan(v, depth + 1) end
  end
end
scan(package.loaded, 0)
scan(_G, 0)
-- walk the class tree both ways
local again = true
while again do
  again = false
  for c in pairs(classes) do
    local s = rawget(c, 'super')
    if s and not classes[s] then classes[s] = true; again = true end
    local subs = rawget(c, 'subclasses')
    if type(subs) == 'table' then for sc in pairs(subs) do if not classes[sc] then classes[sc] = true; again = true end end end
  end
end
local out = io.open('build/probe_mc.txt', 'w')
local nfun, n = 0, 0
local names = {}
for c in pairs(classes) do names[#names + 1] = c end
table.sort(names, function(a, b) return tostring(a.name) < tostring(b.name) end)
for _, c in ipairs(names) do
  n = n + 1
  local d = c.__instanceDict
  local idx = rawget(d, '__index')
  local desc
  if idx == d then desc = 'plain (dict)'
  elseif type(idx) == 'function' then
    nfun = nfun + 1
    local fdesc = '?'
    for i = 1, 5 do
      local un, uv = debug.getupvalue(idx, i)
      if not un then break end
      if un == 'f' then
        if type(uv) == 'function' then local inf = debug.getinfo(uv, 'S'); fdesc = 'function ' .. inf.short_src .. ':' .. inf.linedefined
        elseif type(uv) == 'table' then
          fdesc = 'table'
          for c2 in pairs(classes) do if c2.__instanceDict == uv then fdesc = 'dict of ' .. tostring(c2.name) end end
        else fdesc = type(uv) end
      end
    end
    local inf = debug.getinfo(idx, 'S')
    desc = 'WRAPPER ' .. inf.short_src .. ':' .. inf.linedefined .. ' -> f = ' .. fdesc
  else desc = type(idx) end
  out:write(string.format('%-40s super=%-30s %s\n', tostring(c.name), tostring(c.super and c.super.name), desc))
end
out:write(string.format('%d classes, %d with the function wrapper\n', n, nfun))
out:close()
