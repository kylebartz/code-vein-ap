local catalog = require("catalog")
local items, locations, locationsById = {}, {}, {}
for _, item in ipairs(catalog.items) do
	items[item.id] = item.key
end
for _, location in ipairs(catalog.locations) do
	locations[location.key] = location
	locationsById[location.id] = location
end

local room = 0
local seen, checked, present = {}, {}, {}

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

function Access(key)
	if not slotCompatible() then
		return AccessibilityLevel.Inspect
	end

	local location = locations[key]
	if room > 0 and not present[location.id] then
		return AccessibilityLevel.Inspect
	end

	for id, count in pairs(location.requires) do
		if not items[tonumber(id)] or type(count) ~= "number" or count < 1 or count % 1 ~= 0 then
			return AccessibilityLevel.Inspect
		end
	end
	for id, count in pairs(location.requires) do
		if Tracker:ProviderCountForCode(items[tonumber(id)]) < count then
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

Tracker:AddItems("data/items.json")
if Tracker.ActiveVariantUID == "map" then
	Tracker:AddMaps("route.json")
end
Tracker:AddLocations("data/locations.json")
Tracker:AddLayouts(Tracker.ActiveVariantUID .. "/layout.json")

local accessLabel = {
	[AccessibilityLevel.Normal] = "OPEN",
	[AccessibilityLevel.None] = "LOCK",
	[AccessibilityLevel.Inspect] = "?",
}

local function refresh()
	if Tracker.BulkUpdate then
		return
	end

	local remaining, unknown = 0, 0
	for key, location in pairs(locations) do
		local count = object(location.section).AvailableChestCount
		local label = count == 0 and "DONE" or accessLabel[Access(key)]
		object("access_" .. key):SetOverlay(label)
		if IsVisible(key) then
			if room > 0 and not present[location.id] then
				unknown = unknown + 1
			else
				remaining = remaining + count
			end
		end
	end

	local status = object("tracking_status")
	if not slotCompatible() then
		status:SetOverlay("Incompatible slot data · availability unknown")
		return
	end
	local source = room > 0 and "Room snapshot" or "Manual tracking"
	local suffix = unknown > 0 and (" · " .. unknown .. " unknown") or ""
	status:SetOverlay(source .. "   ·   " .. remaining .. " checks remaining" .. suffix)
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
	seen, checked, present = {}, {}, {}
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
	for _, code in pairs(items) do
		local item = object(code)
		item.IgnoreUserInput = true
		item.AcquiredCount = 0
	end
	for _, location in pairs(locations) do
		object(location.section).AvailableChestCount = checked[location.id] and 0 or 1
	end
	Tracker.BulkUpdate = false
	refresh()
end

local function receive(index, id)
	local code = items[id]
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
		checked[id] = true
		object(location.section).AvailableChestCount = 0
	end
end

ScriptHost:AddWatchForCode("Manual feature", "extra_pickups", refresh)
for _, code in pairs(items) do
	ScriptHost:AddWatchForCode(code .. " access", code, refresh)
end
ScriptHost:AddOnLocationSectionChangedHandler("Remaining checks", function(section)
	if room > 0 then
		for id, location in pairs(locationsById) do
			if location.section == "@" .. section.FullID then
				local remaining = checked[id] and 0 or 1
				if section.AvailableChestCount ~= remaining then
					section.AvailableChestCount = remaining
				end
				break
			end
		end
	end
	refresh()
end)
Archipelago:AddClearHandler("Room snapshot", clear)
Archipelago:AddItemHandler("Item receipts", receive)
Archipelago:AddLocationHandler("Checked locations", check)
refresh()
