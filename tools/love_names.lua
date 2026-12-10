-- Count, over all game bytecode, the string constants that are LÖVE 0.10.2 API names (module functions and
-- object methods, from the public API list below). Complements love_api_scan.lua, which misses aliases.
-- Usage: luajit tools/love_names.lua build/game
local jutil = require("jit.util")
local names = [[
draw arc circle clear discard ellipse line points polygon present print printf rectangle stencil
newCanvas newFont newImage newImageFont newMesh newParticleSystem newQuad newScreenshot newShader newSpriteBatch newText newVideo
setNewFont getBackgroundColor getBlendMode getCanvas getColor getColorMask getDefaultFilter getFont getLineWidth getLineStyle
getPointSize getScissor getShader getStencilTest isWireframe setBackgroundColor setBlendMode setCanvas setColor setColorMask
setDefaultFilter setFont setLineWidth setLineStyle setLineJoin setPointSize setScissor intersectScissor setShader setStencilTest
setWireframe push pop origin rotate scale shear translate getDimensions getWidth getHeight getStats getSystemLimits getSupported
captureScreenshot isGammaCorrect
add addLayer attachAttribute clear flush getBufferSize getColor getCount getTexture set setBufferSize setColor setDrawRange
setTexture getImage setImage bind unbind
setWrap getWrap setFilter getFilter setMipmapFilter getMipmapFilter getData refresh replacePixels renderTo newImageData
getPixel setPixel mapPixel paste encode getString getSize
setViewport getViewport getTextureDimensions
getWrap getAscent getBaseline getDescent getLineHeight setLineHeight getWidth getWrap hasGlyphs setFallbacks
send sendColor getWarnings getExternVariable hasUniform
emit getBufferSize getCount getDirection getEmissionArea getEmitterLifetime getInsertMode getLinearAcceleration
getOffset getParticleLifetime getPosition getRadialAcceleration getRotation getSizes getSpeed getSpin getSpread
getTangentialAcceleration hasRelativeRotation isActive isPaused isStopped moveTo pause reset setAreaSpread setBufferSize
setColors setDirection setEmissionRate setEmitterLifetime setInsertMode setLinearAcceleration setLinearDamping setOffset
setParticleLifetime setPosition setQuads setRadialAcceleration setRelativeRotation setRotation setSizeVariation setSizes
setSpeed setSpin setSpinVariation setSpread setTangentialAcceleration start stop update
play pause resume rewind seek tell setLooping isLooping setVolume getVolume setPitch setPosition isPlaying isStopped isPaused
setAttenuationDistances setVelocity getDuration clone queue getFreeBufferCount setRelative isRelative setVolumeLimits
newSource newSoundData newDecoder getSourceCount setDistanceModel setOrientation getActiveSourceCount
newThread newChannel getChannel demand peek pop push supply wait getError isRunning
]]
local want = {}
for n in names:gmatch("%S+") do want[n] = 0 end
local function scan(fn)
  local i = -1
  while true do
    local k = jutil.funck(fn, i)
    if k == nil then break end
    if type(k) == "string" and want[k] then want[k] = want[k] + 1
    elseif type(k) == "proto" or type(k) == "function" then scan(k) end
    i = i - 1
  end
end
local p = io.popen('find "' .. arg[1] .. '" -name "*.lua"')
for path in p:lines() do local fn = loadfile(path); if fn then scan(fn) end end
p:close()
local ks = {}
for k, v in pairs(want) do if v > 0 then ks[#ks + 1] = k end end
table.sort(ks)
for _, k in ipairs(ks) do io.write(k, "=", want[k], " ") end
print()
