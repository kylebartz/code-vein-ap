-- Runs init.lua from the files extracted from a packaged ZIP, with PopTracker's callback
-- surface mocked. Usage: lua callbacks.lua <extracted pack> <variant> <shipped|gated|unknown|underground>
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

-- The map variant's locations have one plain section each, which PopTracker marks itself: its
-- AvailableChestCount, 0 once marked.
local bindings, order, sectionHandlers = {}, {}, {}
local function loadLocations(_, path)
	assert(path == (variant == "map" and "data/map_locations.json" or "data/locations.json"), path)
	for line in io.lines(pack .. "/test-bindings.tsv") do
		local field = "([^\t]+)"
		local key, hosted, visibility, access, section = line:match(
			"^" .. field .. "\t" .. field .. "\t" .. field .. "\t" .. field .. "\t([^\t]*)$"
		)
		assert(key and not bindings[key], line)
		bindings[key] = { hosted = hosted, visibility = visibility, access = access, section = section }
		order[#order + 1] = key
		if variant == "map" then
			objects["@" .. section] = { FullID = section, ChestCount = 1, AvailableChestCount = 1 }
		end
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
	AddOnLocationSectionChangedHandler = function(_, name, callback)
		sectionHandlers[name] = callback
	end,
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

-- A click on a check's section on the map, as PopTracker applies it before telling the pack.
local function section(key)
	return objects["@" .. bindings[key].section]
end
local function markOnMap(key, marked)
	local target = section(key)
	target.AvailableChestCount = marked and 0 or 1
	for _, handler in pairs(sectionHandlers) do
		handler(target)
	end
end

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
	if variant ~= "map" then
		return
	end
	-- The map shows each check's completion in its section and has no status line: its pack
	-- settings say only that the room's settings can't be read.
	for _, key in ipairs(order) do
		assert(section(key).AvailableChestCount == (cleared(key) and 0 or 1), key)
	end
	local roomError = Tracker:FindObjectForCode("room_error")
	local failed = text:find("^Incompatible") ~= nil
	local message = "Can't read room settings. Check tracker and world versions."
	assert(roomError.overlay == (failed and message or ""), roomError.overlay)
	assert((roomError.Icon ~= nil) == failed)
end

for key in pairs(bindings) do
	assert(row(key).align == "left", key)
end

local function slotData(extraPickups, oliverSeal)
	return {
		slot_data_version = 1,
		data_version = 2,
		goal = "oliver",
		features = { extra_pickups = extraPickups, oliver_seal = oliverSeal == true },
	}
end

if scenario == "underground" then
	-- #124 offline placement restriction. The exit sides and arena depend on Oliver's Seal
	-- when enabled. Neither sending nor receiving an ordinary item clears that restriction.
	assert(variant == "checks" and #order == 34)
	local gated = { oliver = true, city_passage = true, city_tunnel = true }
	for _, extraPickups in ipairs({ false, true }) do
		for _, needsSeal in ipairs({ false, true }) do
			local slot = slotData(extraPickups, needsSeal)
			slot.data_version = 3
			Archipelago.CheckedLocations = {}
			Archipelago.MissingLocations = {}
			for id = 611000, 611033 do
				if id ~= 611004 or extraPickups then
					table.insert(Archipelago.MissingLocations, id)
				end
			end
			callbacks.clear(slot)
			callbacks.item(0, 610019)
			for _, key in ipairs(order) do
				local active = key ~= "locker_coin" or extraPickups
				assert(visible(key) == active and not cleared(key), key)
				local blocked = needsSeal and gated[key]
				if active then
					local expected = blocked and AccessibilityLevel.None or AccessibilityLevel.Normal
					assert(access(key) == expected, key)
				end
				expectRow(key, not active and "inactive" or blocked and "blocked" or "open")
			end
			callbacks.location(611026)
			expectRow("city_passage", "cleared")
			callbacks.item(1, 610004)
			changed("seal_oliver_collins")
			for key in pairs(gated) do
				assert(access(key) == AccessibilityLevel.Normal, key)
			end
			for _, id in ipairs(Archipelago.MissingLocations) do
				callbacks.location(id)
			end
			local count = extraPickups and 34 or 33
			expectStatus("Room · " .. count .. "/" .. count .. " cleared · 0 reachable")
			Archipelago.CheckedLocations = Archipelago.MissingLocations
			Archipelago.MissingLocations = {}
			callbacks.clear(slot)
			expectStatus("Room · " .. count .. "/" .. count .. " cleared · 0 reachable")
		end
	end
	callbacks.clear(slotData(true, false))
	for _, key in ipairs(order) do
		expectRow(key, "unknown")
	end
	print("underground checks callbacks passed")
	return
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

-- The only receipt counter is Oliver's Seal, the one item a rule names (data/catalog.json).
local seal, sealSetting = objects.seal_oliver_collins, objects.oliver_seal
for code, object in pairs(objects) do
	assert(object.Type ~= "consumable" or object == seal, code .. " is a receipt counter")
end
assert(seal.Type == "consumable" and not objects.awake_mj018)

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
expectStatus("Manual · 1/5 cleared · 4 reachable")
if variant == "map" then
	-- Marking on the map is the same manual marking; an inactive check's section stays unmarked.
	markOnMap("oliver", true)
	assert(cleared("oliver"))
	expectStatus("Manual · 2/5 cleared · 3 reachable")
	markOnMap("oliver", false)
	assert(not cleared("oliver"))
	extra.Active = false
	changed("extra_pickups")
	markOnMap("locker_coin", true)
	assert(not cleared("locker_coin") and section("locker_coin").AvailableChestCount == 1)
	extra.Active = true
	changed("extra_pickups")
	expectStatus("Manual · 1/5 cleared · 4 reachable")
end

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
if variant == "map" then
	markOnMap("oliver", true)
	markOnMap("awake_add4", false)
	assert(not cleared("oliver") and cleared("awake_add4"), "nor a click on the map")
	expectStatus("Room · 1/4 cleared · 3 reachable")
end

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
	{ slot_data_version = 2, data_version = 2, goal = "oliver", features = other.features },
	{ slot_data_version = 1, data_version = 99, goal = "oliver", features = other.features },
	{ slot_data_version = 1, data_version = 2, goal = "other", features = other.features },
	{
		slot_data_version = 1,
		data_version = 2,
		goal = "oliver",
		features = { extra_pickups = 1, oliver_seal = false },
	},
	{ slot_data_version = 1, data_version = 2, goal = "oliver", features = {} },
	-- A room from before the Seal (data version 1), and the Seal setting missing or not a boolean.
	{ slot_data_version = 1, data_version = 1, goal = "oliver", features = { extra_pickups = true } },
	{ slot_data_version = 1, data_version = 2, goal = "oliver", features = { extra_pickups = true } },
	{
		slot_data_version = 1,
		data_version = 2,
		goal = "oliver",
		features = { extra_pickups = true, oliver_seal = "on" },
	},
}) do
	callbacks.clear(incompatible)
	callbacks.location(611001)
	callbacks.item(0, 610004)
	assert(seal.AcquiredCount == 0, "an incompatible room counts no Seal")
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

-- The mod's partner option (data/README.md) changes nothing the tracker shows.
for _, partner in ipairs({ "none", "vanilla" }) do
	local withPartner = slotData(true)
	withPartner.partner = partner
	callbacks.clear(withPartner)
	assert(visible("locker_coin") and access("locker_coin") == AccessibilityLevel.Normal, partner)
	expectStatus("Room · 1/5 cleared · 4 reachable")
end

-- Oliver's Seal (#120). With the setting on, Oliver needs the Seal and nothing else: the same
-- table as the world's (apworld/tests/test_underground.py), whether or not his check is cleared.
local function expectSealRule(gated, held)
	for _, key in ipairs(order) do
		if visible(key) then
			local open = key ~= "oliver" or not gated or held
			local level = access(key)
			assert(
				level == (open and AccessibilityLevel.Normal or AccessibilityLevel.None),
				key .. " gated " .. tostring(gated) .. " held " .. tostring(held)
			)
		end
	end
end

-- Each room: its setting and the Seal's receipt decide Oliver's access; his check changes only
-- his row. The mock fires PopTracker's watch for a count change by hand, as `changed` does.
for _, gated in ipairs({ false, true }) do
	for _, held in ipairs({ false, true }) do
		Archipelago.CheckedLocations = {}
		Archipelago.MissingLocations = { 611000, 611001, 611002, 611003 }
		callbacks.clear(slotData(false, gated))
		assert(sealSetting.Active == gated and seal.AcquiredCount == 0 and seal.IgnoreUserInput)
		expectSealRule(gated, false)
		if held then
			callbacks.item(0, 610004)
			callbacks.item(0, 610004)
			assert(seal.AcquiredCount == 1, "a receipt index counts once")
			changed("seal_oliver_collins")
		end
		expectSealRule(gated, held)
		expectRow("oliver", (gated and not held) and "blocked" or "open")
		-- A collected Oliver (his own play, or !collect) is DONE; his access is unchanged.
		callbacks.location(611003)
		assert(cleared("oliver"))
		expectRow("oliver", "cleared")
		expectSealRule(gated, held)
		-- Ordinary receipts never open him.
		for index = 1, 8 do
			callbacks.item(index, 610000 + index % 4)
		end
		expectSealRule(gated, held)
	end
end

-- Reconnect to the gated room: the snapshot starts from no Seal, the replayed receipt gives it.
Archipelago.CheckedLocations = { 611003 }
Archipelago.MissingLocations = { 611000, 611001, 611002 }
callbacks.clear(slotData(false, true))
assert(cleared("oliver") and seal.AcquiredCount == 0)
expectSealRule(true, false)
expectStatus("Room · 1/4 cleared · 3 reachable")
callbacks.item(3, 610004)
changed("seal_oliver_collins")
expectSealRule(true, true)
expectStatus("Room · 1/4 cleared · 3 reachable")
Archipelago.CheckedLocations = {}
Archipelago.MissingLocations = { 611000, 611001, 611002, 611003 }
callbacks.clear(slotData(false, true))
expectRow("oliver", "blocked")
expectStatus("Room · 0/4 cleared · 3 reachable · 1 blocked")

-- An incompatible room counts no Seal: everything is unknown.
callbacks.clear({
	slot_data_version = 1,
	data_version = 2,
	goal = "oliver",
	features = { extra_pickups = false },
})
callbacks.item(0, 610004)
assert(seal.AcquiredCount == 0 and access("oliver") == AccessibilityLevel.Inspect)
print(variant .. " shipped callbacks passed")
