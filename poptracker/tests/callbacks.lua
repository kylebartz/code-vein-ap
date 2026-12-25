-- Run against the files extracted from the packaged ZIP.
local pack = assert(arg[1])
package.path = pack .. "/scripts/?.lua;" .. package.path
local catalog = require("catalog")
local objects = {}
local function item(code, active, count)
	local result = {
		Active = active,
		AcquiredCount = count,
		SetOverlay = function(self, text)
			self.overlay = text
		end,
	}
	objects[code] = result
	return result
end

local extra = item("extra_pickups", false)
local awake = item("awake_mj018", false, 0)
local coin = item("antique_coin", false, 0)
item("heavy_axe", false, 0)
item("juggernaut_sledgehammer", false, 0)
local status = item("tracking_status", true)
local sections = {}
local bindings = {}
local function loadLocations(_, path)
	assert(path == "data/locations.json")
	for line in io.lines(pack .. "/test-bindings.tsv") do
		local key, fullId, hosted, visibilityRule, accessRule =
			line:match("^([^\t]+)\t([^\t]+)\t([^\t]+)\t([^\t]+)\t([^\t]+)$")
		assert(key and not bindings[key], line)
		local section = { AvailableChestCount = 1, FullID = fullId }
		objects["@" .. fullId] = section
		sections[key] = section
		bindings[key] = { visibility = visibilityRule, access = accessRule }
		item(hosted, true)
	end
end

local function visible(key)
	local callback, argument = bindings[key].visibility:match("^%$([%w_]+)|([%w_]+)$")
	return assert(_G[callback], key .. " visibility binding")(argument)
end

local function access(key)
	local callback, argument = bindings[key].access:match("^%^%$([%w_]+)|([%w_]+)$")
	return assert(_G[callback], key .. " access binding")(argument)
end

local variant = arg[2]
local callbacks = {}
local compatibility
Tracker = {
	ActiveVariantUID = variant,
	AddItems = function(_, path)
		assert(path == "data/items.json")
	end,
	AddMaps = function(_, path)
		assert(variant == "map" and path == "route.json")
	end,
	AddLocations = loadLocations,
	AddLayouts = function(_, path)
		assert(path == variant .. "/layout.json")
	end,
	FindObjectForCode = function(_, code)
		return assert(objects[code], code)
	end,
	ProviderCountForCode = function(_, code)
		if code == "slot_valid" then
			assert(compatibility.PotentialCodes[1] == code)
			return compatibility:ProvidesCodeFunc(code)
		end
		local object = assert(objects[code], code)
		return object.AcquiredCount or (object.Active and 1 or 0)
	end,
}
ScriptHost = {
	AddWatchForCode = function(_, _, code, callback)
		callbacks[code] = callback
	end,
	AddOnLocationSectionChangedHandler = function(_, _, callback)
		callbacks.section = callback
	end,
	CreateLuaItem = function()
		local properties = {}
		compatibility = {
			Set = function(_, key, value)
				properties[key] = value
			end,
			Get = function(_, key)
				return properties[key]
			end,
		}
		return compatibility
	end,
}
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
AccessibilityLevel = { Normal = 1, None = 0, Inspect = 2 }
local scenario = arg[3]
if scenario then
	assert(scenario == "gated" or scenario == "unknown")
	for _, row in ipairs(catalog.locations) do
		if row.key == "oliver" then
			row.requires = { ["610000"] = 2, ["610003"] = 1 }
			if scenario == "unknown" then
				row.requires["999999"] = 1
			end
		end
	end
end
dofile(pack .. "/scripts/init.lua")

-- The shared requires shape interprets receipt counts as an AND.
if scenario == "gated" then
	assert(access("oliver") == AccessibilityLevel.None)
	assert(objects.access_oliver.overlay == "LOCK")
	awake.AcquiredCount = 1
	coin.AcquiredCount = 1
	assert(access("oliver") == AccessibilityLevel.None)
	awake.AcquiredCount = 2
	coin.AcquiredCount = 0
	assert(access("oliver") == AccessibilityLevel.None)
	coin.AcquiredCount = 1
	callbacks.antique_coin()
	assert(access("oliver") == AccessibilityLevel.Normal)
	assert(objects.access_oliver.overlay == "OPEN")
	return
elseif scenario == "unknown" then
	assert(access("oliver") == AccessibilityLevel.Inspect)
	assert(objects.access_oliver.overlay == "?")
	return
end

-- The shipped catalog has four initially reachable checks and an optional fifth.
assert(status.overlay == "Manual tracking   ·   4 checks remaining", status.overlay)
local defaultChecks = { awake_add4 = true, awake_uc4 = true, first_chest = true, oliver = true }
local function assertStartingAccess(extraPickups)
	for key in pairs(defaultChecks) do
		assert(sections[key], key)
	end
	assert(sections.locker_coin)
	for key in pairs(sections) do
		assert(defaultChecks[key] or key == "locker_coin", key)
		local expected = defaultChecks[key] or extraPickups
		assert(visible(key) == expected, key .. " visibility")
		if expected then
			assert(access(key) == AccessibilityLevel.Normal, key .. " access with empty inventory")
			assert(objects["access_" .. key].overlay == "OPEN", key .. " badge")
		end
	end
end
assertStartingAccess(false)
extra.Active = true
callbacks.extra_pickups()
assertStartingAccess(true)
assert(visible("locker_coin") and status.overlay:find("5 checks"))
sections.oliver.AvailableChestCount = 0
callbacks.section(sections.oliver)
assert(status.overlay:find("4 checks"))
assert(objects.access_oliver.overlay == "DONE")

-- Room snapshot replaces manual state. Exclusion from progression placement has
-- no protocol bit. A check in missing_locations remains active and reachable.
Archipelago.CheckedLocations = { 611000 }
Archipelago.MissingLocations = { 611001, 611002, 611003 }
local slot = {
	slot_data_version = 1,
	data_version = 1,
	goal = "oliver",
	features = { extra_pickups = false },
}
callbacks.clear(slot)
assert(not extra.Active and not visible("locker_coin"))
assert(awake.IgnoreUserInput and coin.AcquiredCount == 0)
assert(sections.oliver.AvailableChestCount == 1)
assert(sections.awake_add4.AvailableChestCount == 0)
assert(sections.first_chest.AvailableChestCount == 1 and visible("first_chest"))
assert(access("first_chest") == AccessibilityLevel.Normal)
assert(status.overlay:find("3 checks"))
callbacks.location(611002)
callbacks.location(611002)
callbacks.section(sections.first_chest)
assert(sections.first_chest.AvailableChestCount == 0 and status.overlay:find("2 checks"))
sections.first_chest.AvailableChestCount = 1
callbacks.section(sections.first_chest)
assert(sections.first_chest.AvailableChestCount == 0)

callbacks.item(1, 610000)
callbacks.item(0, 610000)
callbacks.item(1, 610000)
callbacks.item(2, 590000) -- #19 stand-in: absent from the #73 tracker.
assert(awake.AcquiredCount == 2)

-- Reconnect and replay from zero, then switch to the other seed.
Archipelago.CheckedLocations = { 611000, 611002 }
Archipelago.MissingLocations = { 611001, 611003 }
callbacks.clear(slot)
callbacks.item(0, 610000)
callbacks.item(1, 610000)
assert(awake.AcquiredCount == 2 and status.overlay:find("2 checks"))
Archipelago.CheckedLocations = { 611001 }
Archipelago.MissingLocations = { 611000, 611002, 611003, 611004 }
slot.features.extra_pickups = true
callbacks.clear(slot)
callbacks.item(0, 610003)
assert(awake.AcquiredCount == 0 and coin.AcquiredCount == 1)
assert(sections.awake_add4.AvailableChestCount == 1 and status.overlay:find("4 checks"))
assert(sections.awake_uc4.AvailableChestCount == 0)
assert(visible("locker_coin") and access("locker_coin") == AccessibilityLevel.Normal)

for _, incompatible in ipairs({
	{},
	{ slot_data_version = 2, data_version = 1, goal = "oliver", features = slot.features },
	{ slot_data_version = 1, data_version = 99, goal = "oliver", features = slot.features },
	{ slot_data_version = 1, data_version = 1, goal = "other", features = slot.features },
	{ slot_data_version = 1, data_version = 1, goal = "oliver", features = { extra_pickups = 1 } },
	{ slot_data_version = 1, data_version = 1, goal = "oliver", features = {} },
}) do
	callbacks.clear(incompatible)
	callbacks.item(0, 610003)
	callbacks.location(611001)
	assert(coin.AcquiredCount == 0 and sections.awake_uc4.AvailableChestCount == 1)
	assert(visible("locker_coin") and access("locker_coin") == AccessibilityLevel.Inspect)
	assert(status.overlay:find("availability unknown"))
	assert(objects.access_awake_uc4.overlay == "?")
end
callbacks.clear(slot)
assert(visible("locker_coin") and access("locker_coin") == AccessibilityLevel.Normal)
print(variant .. " callbacks passed")
