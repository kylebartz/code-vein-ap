-- Runs init.lua from the files extracted from a packaged ZIP, with PopTracker's callback
-- surface mocked. Usage: lua callbacks.lua <extracted pack> <variant> <shipped|gated|unknown>
local pack, variant, scenario = assert(arg[1]), assert(arg[2]), assert(arg[3])
package.path = pack .. "/scripts/?.lua;" .. package.path

-- PopTracker 0.36.0's values (api/lua/definition/poptracker.lua).
AccessibilityLevel = {
	None = 0,
	Partial = 1,
	Inspect = 3,
	SequenceBreak = 5,
	Normal = 6,
	Cleared = 7,
}
ImageReference = {
	FromPackRelativePath = function(_, path)
		return path
	end,
}

local objects, luaItems, watches = {}, {}, {}
local function jsonItem(code, kind, active)
	objects[code] = {
		Type = kind,
		Active = active,
		AcquiredCount = kind == "consumable" and 0 or nil,
		SetOverlay = function(self, text)
			self.overlay = text
		end,
	}
end

-- package test writes one line per items.json entry: code, type, initial state.
local function loadItems(_, path)
	assert(path == "data/items.json")
	for line in io.lines(pack .. "/test-items.tsv") do
		local code, kind, active = line:match("^([^\t]+)\t([^\t]+)\t([^\t]+)$")
		jsonItem(code, kind, active == "true")
	end
end

local bindings, order = {}, {}
local function loadLocations(_, path)
	assert(path == "data/locations.json")
	for line in io.lines(pack .. "/test-bindings.tsv") do
		local field = "([^\t]+)"
		local key, hosted, visibility, access =
			line:match("^" .. field .. "\t" .. field .. "\t" .. field .. "\t" .. field .. "$")
		assert(key and not bindings[key], line)
		bindings[key] = { hosted = hosted, visibility = visibility, access = access }
		order[#order + 1] = key
	end
end

local function lookup(code)
	if objects[code] then
		return objects[code]
	end
	for _, item in ipairs(luaItems) do
		if item.CanProvideCodeFunc and item:CanProvideCodeFunc(code) then
			return item
		end
	end
end

local function changed(code)
	if watches[code] then
		watches[code]()
	end
end

Tracker = {
	ActiveVariantUID = variant,
	AddItems = loadItems,
	AddMaps = function(_, path)
		assert(variant == "map" and path == "route.json")
	end,
	AddLocations = loadLocations,
	AddLayouts = function(_, path)
		assert(path == variant .. "/layout.json")
	end,
	FindObjectForCode = function(_, code)
		return assert(lookup(code), code)
	end,
	ProviderCountForCode = function(_, code)
		for _, item in ipairs(luaItems) do
			if item.PotentialCodes and item.PotentialCodes[1] == code then
				return item:ProvidesCodeFunc(code)
			end
		end
		local object = assert(objects[code], code)
		if object.Type == "consumable" then
			return object.AcquiredCount
		end
		return object.Active and 1 or 0
	end,
}
ScriptHost = {
	AddWatchForCode = function(_, _, code, callback)
		watches[code] = callback
	end,
	CreateLuaItem = function()
		local properties = {}
		local item = {}
		function item:Set(key, value)
			properties[key] = value
			if self.PropertyChangedFunc then
				self:PropertyChangedFunc(key, value)
			end
		end
		function item:Get(key)
			return properties[key]
		end
		function item:SetOverlay(text)
			self.overlay = text
		end
		function item:SetOverlayAlign(align)
			self.align = align
		end
		function item:SetOverlayFontSize(size)
			self.fontSize = size
		end
		luaItems[#luaItems + 1] = item
		return item
	end,
}
local callbacks = {}
Archipelago = {
	AddClearHandler = function(_, _, callback)
		callbacks.clear = callback
	end,
	AddItemHandler = function(_, _, callback)
		callbacks.item = callback
	end,
	AddLocationHandler = function(_, _, callback)
		callbacks.location = callback
	end,
}
dofile(pack .. "/scripts/init.lua")

-- Helpers that read state the way PopTracker does: through the packaged bindings.
local function call(rule, key)
	local callback, argument = rule:match("^%^?%$([%w_]+)|([%w_]+)$")
	assert(argument == key, rule)
	return assert(_G[callback], rule)(argument)
end
local function visible(key)
	return call(bindings[key].visibility, key)
end
local function access(key)
	local level = call(bindings[key].access, key)
	assert(level ~= AccessibilityLevel.SequenceBreak, key .. ": no sequence break is known")
	return level
end
local function row(key)
	return Tracker:FindObjectForCode(bindings[key].hosted)
end
local function cleared(key)
	return Tracker:ProviderCountForCode(bindings[key].hosted) == 1
end
local status = objects.tracking_status
local extra = objects.extra_pickups

-- A row's text and shape both name its state.
local function expectRow(key, state)
	local item = row(key)
	if state == "inactive" then
		assert(item.overlay == "" and item.Icon == "images/check_inactive.png", key)
		return
	end
	local labels = { open = "OPEN", blocked = "LOCKED", unknown = "UNKNOWN", cleared = "DONE" }
	local text = labels[state] .. "   " .. item.Name
	assert(item.overlay == text, key .. ": " .. tostring(item.overlay))
	assert(item.Icon == "images/check_" .. state .. ".png", key .. ": " .. tostring(item.Icon))
end

local function expectStatus(text)
	assert(status.overlay == text, status.overlay)
end

for key in pairs(bindings) do
	assert(row(key).align == "left", key)
end

local function slotData(extraPickups)
	return {
		slot_data_version = 1,
		data_version = 1,
		goal = "oliver",
		features = { extra_pickups = extraPickups },
	}
end

if scenario == "gated" then
	-- The synthetic rule makes Oliver need 2 Awake MJ018 and 1 Antique Coin: an AND of counts.
	local awake, coin = objects.awake_mj018, objects.antique_coin
	assert(awake and coin and not objects.heavy_axe and not objects.juggernaut_sledgehammer)
	assert(access("oliver") == AccessibilityLevel.None)
	expectRow("oliver", "blocked")
	expectStatus("Manual · 0/4 cleared · 3 reachable · 1 blocked")
	awake.AcquiredCount = 2
	changed("awake_mj018")
	assert(access("oliver") == AccessibilityLevel.None)
	coin.AcquiredCount = 1
	changed("antique_coin")
	assert(access("oliver") == AccessibilityLevel.Normal)
	expectRow("oliver", "open")

	-- Room receipts count once per index; only the required items have counters.
	Archipelago.CheckedLocations = {}
	Archipelago.MissingLocations = { 611000, 611001, 611002, 611003 }
	callbacks.clear(slotData(false))
	assert(awake.AcquiredCount == 0 and coin.AcquiredCount == 0 and awake.IgnoreUserInput)
	expectRow("oliver", "blocked")
	callbacks.item(0, 610000)
	callbacks.item(0, 610000)
	callbacks.item(1, 610001)
	callbacks.item(2, 610003)
	assert(awake.AcquiredCount == 1 and coin.AcquiredCount == 1)
	assert(access("oliver") == AccessibilityLevel.None)
	callbacks.item(3, 610000)
	assert(access("oliver") == AccessibilityLevel.Normal)
	print(variant .. " gated callbacks passed")
	return
elseif scenario == "unknown" then
	assert(access("oliver") == AccessibilityLevel.Inspect)
	expectRow("oliver", "unknown")
	expectStatus("Manual · 0/4 cleared · 3 reachable · 1 unknown")
	print(variant .. " unknown-rule callbacks passed")
	return
end
assert(scenario == "shipped", scenario)

-- The shipped seed has no item gates: no item counter exists at all.
for code, object in pairs(objects) do
	assert(object.Type ~= "consumable", code .. " is a receipt counter")
end

-- Manual: four checks open with nothing collected; the locker is hidden until enabled.
local defaults = { "awake_add4", "awake_uc4", "first_chest", "oliver" }
local function expectStart(extraPickups)
	for _, key in ipairs(defaults) do
		assert(visible(key), key)
		assert(access(key) == AccessibilityLevel.Normal, key)
		expectRow(key, "open")
	end
	assert(visible("locker_coin") == extraPickups)
	expectRow("locker_coin", extraPickups and "open" or "inactive")
end
expectStart(false)
expectStatus("Manual · 0/4 cleared · 4 reachable")
row("locker_coin"):OnLeftClickFunc()
assert(not cleared("locker_coin"), "an inactive check cannot be marked")
extra.Active = true
changed("extra_pickups")
expectStart(true)
expectStatus("Manual · 0/5 cleared · 5 reachable")

-- Marking a check changes completion only; its reachability stays as it was.
row("oliver"):OnLeftClickFunc()
assert(cleared("oliver") and access("oliver") == AccessibilityLevel.Normal)
expectRow("oliver", "cleared")
expectStatus("Manual · 1/5 cleared · 4 reachable")
row("oliver"):OnRightClickFunc()
assert(not cleared("oliver"))
expectRow("oliver", "open")
row("first_chest"):OnLeftClickFunc()
local saved = row("first_chest"):SaveFunc()
row("first_chest"):OnRightClickFunc()
row("first_chest"):LoadFunc(saved)
assert(cleared("first_chest"), "saved manual state restores")

-- Room snapshot replaces manual state. Exclusion from progression placement has no
-- protocol bit: a check in missing_locations remains active and reachable.
Archipelago.CheckedLocations = { 611000 }
Archipelago.MissingLocations = { 611001, 611002, 611003 }
local slot = slotData(false)
callbacks.clear(slot)
assert(not extra.Active and extra.IgnoreUserInput and not visible("locker_coin"))
assert(cleared("awake_add4") and not cleared("first_chest") and not cleared("oliver"))
expectRow("awake_add4", "cleared")
expectRow("first_chest", "open")
expectRow("locker_coin", "inactive")
expectStatus("Room · 1/4 cleared · 3 reachable")
row("oliver"):OnLeftClickFunc()
assert(not cleared("oliver"), "the room, not a click, decides completion")

-- No receipt changes any state in the shipped seed: ordinary rewards never gate.
local before = {}
for _, key in ipairs(order) do
	before[key] = { access(key), row(key).overlay, row(key).Icon }
end
for index = 0, 19 do
	callbacks.item(index, 610000 + index % 4)
end
callbacks.item(20, 590000) -- #19 stand-in: absent from the #73 tracker.
for _, key in ipairs(order) do
	local now = { access(key), row(key).overlay, row(key).Icon }
	for i = 1, 3 do
		assert(now[i] == before[key][i], key .. " changed on an ordinary receipt")
	end
end
expectStatus("Room · 1/4 cleared · 3 reachable")

-- Checked updates apply once; a check the room does not list stays unchecked.
callbacks.location(611002)
callbacks.location(611002)
callbacks.location(611004)
assert(cleared("first_chest") and not cleared("locker_coin"))
expectStatus("Room · 2/4 cleared · 2 reachable")

-- Reconnect replays the same room from zero.
Archipelago.CheckedLocations = { 611000, 611002 }
Archipelago.MissingLocations = { 611001, 611003 }
callbacks.clear(slot)
expectStatus("Room · 2/4 cleared · 2 reachable")

-- A room that omits an active check leaves it unknown rather than reachable.
Archipelago.CheckedLocations = { 611000 }
Archipelago.MissingLocations = { 611001, 611002 }
callbacks.clear(slot)
assert(access("oliver") == AccessibilityLevel.Inspect)
expectRow("oliver", "unknown")
expectStatus("Room · 1/4 cleared · 2 reachable · 1 unknown")

-- Switch to the other seed: extra pickups on, a different checked set.
Archipelago.CheckedLocations = { 611001 }
Archipelago.MissingLocations = { 611000, 611002, 611003, 611004 }
local other = slotData(true)
callbacks.clear(other)
assert(extra.Active and visible("locker_coin"))
assert(access("locker_coin") == AccessibilityLevel.Normal)
assert(cleared("awake_uc4") and not cleared("awake_add4") and not cleared("first_chest"))
expectRow("locker_coin", "open")
expectStatus("Room · 1/5 cleared · 4 reachable")

-- Unrecognized slot data: every potential check is shown as unknown, nothing applies.
for _, incompatible in ipairs({
	{},
	{ slot_data_version = 2, data_version = 1, goal = "oliver", features = other.features },
	{ slot_data_version = 1, data_version = 99, goal = "oliver", features = other.features },
	{ slot_data_version = 1, data_version = 1, goal = "other", features = other.features },
	{ slot_data_version = 1, data_version = 1, goal = "oliver", features = { extra_pickups = 1 } },
	{ slot_data_version = 1, data_version = 1, goal = "oliver", features = {} },
}) do
	callbacks.clear(incompatible)
	callbacks.location(611001)
	for _, key in ipairs(order) do
		assert(visible(key) and access(key) == AccessibilityLevel.Inspect, key)
		assert(not cleared(key), key)
		expectRow(key, "unknown")
	end
	expectStatus("Incompatible slot data · availability unknown")
end
callbacks.clear(other)
assert(visible("locker_coin") and access("locker_coin") == AccessibilityLevel.Normal)
expectStatus("Room · 1/5 cleared · 4 reachable")
print(variant .. " shipped callbacks passed")
