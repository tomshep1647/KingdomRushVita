-- PC probe: the world map's view tree (can MapView alone be zoomed?). KV_PROBE=tools/probe_map.lua,SECONDS on the map.
-- Writes build/probe_map.txt; with PZ set, also zooms the map view by PZ around its centre.
local out = {}
local function p(...) local t = {} for i = 1, select('#', ...) do t[#t + 1] = tostring(select(i, ...)) end out[#out + 1] = table.concat(t, ' ') end
local function vs(v) if type(v) == 'table' then return string.format('(%s,%s)', tostring(v.x), tostring(v.y)) end return tostring(v) end
local sm = package.loaded.screen_map
p('screen_map', type(sm))
if type(sm) == 'table' then
  for k, v in pairs(sm) do if type(v) ~= 'function' then p('  sm.' .. tostring(k), type(v), type(v) == 'table' and vs(v.pos) or tostring(v)) end end
  local function walk(view, depth, name)
    if depth > 3 or type(view) ~= 'table' then return end
    p(string.rep('  ', depth) .. tostring(name), 'class', view.class and view.class.name, 'pos', vs(view.pos), 'scale', vs(view.scale),
      'size', vs(view.size), 'anchor', vs(view.anchor), 'id', tostring(view.id))
    if type(view.children) == 'table' then for i, c in ipairs(view.children) do walk(c, depth + 1, i) end end
  end
  walk(sm.window, 0, 'window')
  local mv = sm.map_view or (sm.window and sm.window.map_view)
  p('map_view', type(mv))
  local z = tonumber(os.getenv('PZ') or '')
  if z and type(mv) == 'table' and mv.scale then
    mv.scale.x, mv.scale.y = mv.scale.x * z, mv.scale.y * z
    p('zoomed map_view scale', vs(mv.scale))
  end
end
local f = io.open('build/probe_map.txt', 'w') f:write(table.concat(out, '\n'), '\n') f:close()
