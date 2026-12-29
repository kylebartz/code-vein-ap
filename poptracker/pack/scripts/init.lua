local catalog = require("catalog")

-- Only items that a location's rule counts are tracked; other receipts never change access.
local accessItems, itemsById, locations, locationsById = {}, {}, {}, {}
for _, location in ipairs(catalog.locations) do
	locations[location.key] = location
	locationsById[location.id] = location
end
for _, item in ipairs(catalog.items) do
	itemsById[item.id] = item
	for _, location in ipairs(catalog.locations) do
		if location.requires[tostring(item.id)] then
			accessItems[item.id] = item.key
		end
	end
end

local room = 0
local seen, present = {}, {}

local function slotCompatible()
	return Tracker:ProviderCountForCode("slot_valid") > 0
end

local function object(code)
	return Tracker:FindObjectForCode(code)
end

function IsVisible(key)
	local feature = locations[key].feature
	return not slotCompatible() or not feature or Tracker:ProviderCountForCode(feature) > 0
end

-- Whether a rule's item is in this seed: an item with a feature, such as Oliver's Seal, only
-- while its feature is on. A requirement on an item that isn't is dropped (data/README.md).
local function inSeed(id)
	local item = itemsById[tonumber(id)]
	return not (item and item.feature) or Tracker:ProviderCountForCode(item.feature) > 0
end

-- Reachability only: whether a check is cleared never enters it.
function Access(key)
	if not slotCompatible() then
		return AccessibilityLevel.Inspect
	end

	local location = locations[key]
	if room > 0 and not present[location.id] then
		return AccessibilityLevel.Inspect
	end

	for id, count in pairs(location.requires) do
		local counted = type(count) == "number" and count >= 1 and count % 1 == 0
		if not accessItems[tonumber(id)] or not counted then
			return AccessibilityLevel.Inspect
		end
	end
	for id, count in pairs(location.requires) do
		if inSeed(id) and Tracker:ProviderCountForCode(accessItems[tonumber(id)]) < count then
			return AccessibilityLevel.None
		end
	end
	return AccessibilityLevel.Normal
end

-- A room change invalidates cached rules even when both seeds have the same options.
local compatibility = ScriptHost:CreateLuaItem()
compatibility.PotentialCodes = { "slot_valid" }
compatibility.ProvidesCodeFunc = function(self, code)
	return code == "slot_valid" and self:Get("room_state") >= 0 and 1 or 0
end
compatibility:Set("room_state", 0)

-- Each check is one row: the map popup hosts it and the panel lists it. The row holds the
-- completion; a cleared row shows DONE and any other the reachability that Access gives.
local rows = {}
local refresh
local function setCleared(row, cleared)
	if row:Get("cleared") ~= cleared then
		row:Set("cleared", cleared)
	end
end

local function manualClick(row, cleared)
	if room == 0 and IsVisible(row:Get("key")) then
		setCleared(row, cleared)
	end
end

for _, location in ipairs(catalog.locations) do
	local row = ScriptHost:CreateLuaItem()
	local code = "check_" .. location.key
	row.Name = location.title
	row.PotentialCodes = { code }
	row.CanProvideCodeFunc = function(_, candidate)
		return candidate == code
	end
	-- A hosted item that provides its code lets PopTracker grey out a cleared marker.
	row.ProvidesCodeFunc = function(self, candidate)
		return candidate == code and self:Get("cleared") and 1 or 0
	end
	row.OnLeftClickFunc = function(self)
		manualClick(self, true)
	end
	row.OnRightClickFunc = function(self)
		manualClick(self, false)
	end
	row.SaveFunc = function(self)
		return { cleared = self:Get("cleared") }
	end
	row.LoadFunc = function(self, data)
		if room == 0 and type(data) == "table" then
			setCleared(self, data.cleared == true)
		end
	end
	row:SetOverlayAlign("left")
	row:SetOverlayFontSize(13)
	row:Set("key", location.key)
	row:Set("cleared", false)
	row.PropertyChangedFunc = function()
		refresh()
	end
	rows[location.key] = row
end

local mapVariant = Tracker.ActiveVariantUID == "map"

-- The map variant's pack settings say, only then, that the room's settings can't be read.
local roomError
if mapVariant then
	roomError = ScriptHost:CreateLuaItem()
	roomError.Name = "Room settings"
	roomError.PotentialCodes = { "room_error" }
	roomError.CanProvideCodeFunc = function(_, candidate)
		return candidate == "room_error"
	end
	roomError.ProvidesCodeFunc = function()
		return 0
	end
	roomError:SetOverlayFontSize(11)
end

Tracker:AddItems("data/items.json")
if mapVariant then
	Tracker:AddMaps("route.json")
	Tracker:AddLocations("data/map_locations.json")
else
	Tracker:AddLocations("data/locations.json")
end
Tracker:AddLayouts(Tracker.ActiveVariantUID .. "/layout.json")

-- The map variant marks checks with PopTracker's own sections, one for each check: the row stays
-- the state, and the section shows it. A click on a section clears or restores the row where a
-- click on the row would (manual tracking); anywhere else the section is put back.
local sections, sectionKeys, syncing = {}, {}, false
if mapVariant then
	for _, location in ipairs(catalog.locations) do
		local section = Tracker:FindObjectForCode("@" .. location.title .. "/" .. location.map_section)
		sections[location.key] = section
		sectionKeys[section.FullID] = location.key
	end
end

local function showSection(key)
	local section = sections[key]
	local available = rows[key]:Get("cleared") and 0 or 1
	if section and section.AvailableChestCount ~= available then
		syncing = true
		section.AvailableChestCount = available
		syncing = false
	end
end

if mapVariant then
	ScriptHost:AddOnLocationSectionChangedHandler("Marked on the map", function(section)
		local key = sectionKeys[section.FullID]
		if syncing or not key then
			return
		end
		manualClick(rows[key], section.AvailableChestCount == 0)
		showSection(key)
	end)
end

-- Text and a shape (images/check_*.png) carry every state, not only the colour.
local states = {
	[AccessibilityLevel.Normal] = { "OPEN", "open", "reachable" },
	[AccessibilityLevel.None] = { "LOCKED", "blocked", "blocked" },
	[AccessibilityLevel.Inspect] = { "UNKNOWN", "unknown", "unknown" },
}

local function show(row, label, image)
	row.Icon = ImageReference:FromPackRelativePath("images/check_" .. image .. ".png")
	row:SetOverlay(label)
end

refresh = function()
	if Tracker.BulkUpdate then
		return
	end

	local active, cleared = 0, 0
	local remaining = { reachable = 0, blocked = 0, unknown = 0 }
	for key, row in pairs(rows) do
		showSection(key)
		if not IsVisible(key) then
			show(row, "", "inactive")
		elseif row:Get("cleared") then
			active, cleared = active + 1, cleared + 1
			show(row, "DONE   " .. row.Name, "cleared")
		else
			local state = states[Access(key)]
			active = active + 1
			remaining[state[3]] = remaining[state[3]] + 1
			show(row, state[1] .. "   " .. row.Name, state[2])
		end
	end

	if roomError then
		local failed = not slotCompatible()
		roomError.Icon = failed and ImageReference:FromPackRelativePath("images/status.png") or nil
		roomError:SetOverlay(failed and "Can't read room settings. Check tracker and world versions." or "")
	end

	local status = object("tracking_status")
	if not slotCompatible() then
		status:SetOverlay("Incompatible slot data · availability unknown")
		return
	end
	local source = room > 0 and "Room" or "Manual"
	local parts = { source .. " · " .. cleared .. "/" .. active .. " cleared" }
	for _, state in ipairs({ "reachable", "blocked", "unknown" }) do
		if remaining[state] > 0 or state == "reachable" then
			parts[#parts + 1] = remaining[state] .. " " .. state
		end
	end
	status:SetOverlay(table.concat(parts, " · "))
end

local function validSlot(slot)
	if
		type(slot) ~= "table"
		or slot.slot_data_version ~= 1
		or slot.data_version ~= catalog.data_version
		or slot.goal ~= locationsById[catalog.goal_location].key
		or type(slot.features) ~= "table"
	then
		return false
	end
	for feature in pairs(catalog.features) do
		if type(slot.features[feature]) ~= "boolean" then
			return false
		end
	end
	return true
end

local function clear(slot)
	room = room + 1
	local slotValid = validSlot(slot)
	local checked = {}
	seen, present = {}, {}
	if slotValid then
		for _, id in ipairs(Archipelago.CheckedLocations) do
			checked[id] = true
			present[id] = true
		end
		for _, id in ipairs(Archipelago.MissingLocations) do
			present[id] = true
		end
	end

	Tracker.BulkUpdate = true
	compatibility:Set("room_state", slotValid and room or -room)
	for feature in pairs(catalog.features) do
		local setting = object(feature)
		setting.IgnoreUserInput = true
		setting.Active = slotValid and slot.features[feature]
	end
	for _, code in pairs(accessItems) do
		local item = object(code)
		item.IgnoreUserInput = true
		item.AcquiredCount = 0
	end
	for id, location in pairs(locationsById) do
		setCleared(rows[location.key], checked[id] == true)
	end
	Tracker.BulkUpdate = false
	refresh()
end

local function receive(index, id)
	local code = accessItems[id]
	if not slotCompatible() or seen[index] then
		return
	end
	seen[index] = true
	if code then
		local item = object(code)
		item.AcquiredCount = item.AcquiredCount + 1
	end
end

local function check(id)
	local location = locationsById[id]
	if slotCompatible() and location and present[id] then
		setCleared(rows[location.key], true)
	end
end

for feature in pairs(catalog.features) do
	ScriptHost:AddWatchForCode("Feature " .. feature, feature, refresh)
end
for _, code in pairs(accessItems) do
	ScriptHost:AddWatchForCode("Requirement " .. code, code, refresh)
end
Archipelago:AddClearHandler("Room snapshot", clear)
Archipelago:AddItemHandler("Access receipts", receive)
Archipelago:AddLocationHandler("Checked locations", check)
refresh()
