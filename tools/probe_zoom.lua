-- PC probe: can the battle be zoomed by scaling the game's own world transform (game_scale, game_ref_origin)?
-- Run with KV_PROBE=tools/probe_zoom.lua,SECONDS during a battle. Writes build/probe_zoom.txt.
local out = {}
local function p(...) local t = {} for i = 1, select('#', ...) do t[#t + 1] = tostring(select(i, ...)) end out[#out + 1] = table.concat(t, ' ') end
for k, v in pairs(package.loaded) do if type(k) == 'string' and k:find('game') then p('loaded', k, type(v)) end end
local g = package.loaded.game
if type(g) == 'table' then
  p('screen_w', g.screen_w, 'screen_h', g.screen_h, 'game_scale', g.game_scale)
  if g.game_ref_origin then p('origin', g.game_ref_origin.x, g.game_ref_origin.y) end
  p('camera', g.camera, 'store', g.store, 'game_gui', g.game_gui)
  local gg = g.game_gui
  if gg then p('gui_scale', gg.gui_scale, 'sh', gg.sh, 'sw', gg.sw, 'window', gg.window, gg.window and gg.window.origin and gg.window.origin.x) end
  -- zoom 1.6 keeping the screen point (300, 300) fixed
  local z, cx, cy, H = tonumber(os.getenv('PZ') or '1.6'), 300, 300, g.screen_h
  local o = g.game_ref_origin
  local gs = g.game_scale
  g.game_scale = gs * z
  g.game_ref_origin = { x = z * o.x + (1 - z) * cx, y = z * o.y + (z - 1) * (cy - H) }
  p('zoomed: game_scale', g.game_scale, 'origin', g.game_ref_origin.x, g.game_ref_origin.y)
end
local f = io.open('build/probe_zoom.txt', 'w') f:write(table.concat(out, '\n'), '\n') f:close()
