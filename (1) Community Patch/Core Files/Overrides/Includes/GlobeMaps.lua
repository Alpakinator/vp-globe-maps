-------------------------------------------------------------------------------
--	FILE:	 GlobeMaps.lua
--	PURPOSE: Gives every map script whose world wraps from east to west a "World Shape" option: flat, or a globe.
--	         Included by MapGenerator.lua, before a script defines its own functions. The script makes its flat map as
--	         always, only on a grid of the globe's size; before start positions are chosen, the finished land is laid
--	         around the globe by longitude and latitude, and rivers are run again on the round ground.
-------------------------------------------------------------------------------

GlobeMaps = {};

local OPTION_NAME = "TXT_KEY_MAP_OPTION_WORLD_SHAPE";
local MIN_N, MAX_N = 8, 35;

-- the script's own definitions of the two functions the game asks for before it makes the map
local script = {};

-- a script that says its world does not wrap keeps it flat
local function Wraps(worldSize)
	if not script.GetMapInitData then
		return true;
	end
	local ok, data = pcall(script.GetMapInitData, worldSize or 0);
	return ok and type(data) == "table" and data.WrapX ~= false and data.WrapX ~= 0;
end

local function MapScriptInfo()
	local info = script.GetMapScriptInfo();
	if type(info) ~= "table" or not Map.BecomeGlobe or not Wraps() then
		return info;
	end
	info.CustomOptions = info.CustomOptions or {};
	local highest = 0;
	for i in pairs(info.CustomOptions) do
		if type(i) == "number" and i > highest then
			highest = i;
		end
	end
	info.CustomOptions[highest + 1] = {
		Name = OPTION_NAME,
		Description = "TXT_KEY_MAP_OPTION_WORLD_SHAPE_HELP",
		Values = {
			{ "TXT_KEY_MAP_OPTION_WORLD_SHAPE_FLAT", "TXT_KEY_MAP_OPTION_WORLD_SHAPE_FLAT_HELP" },
			{ "TXT_KEY_MAP_OPTION_WORLD_SHAPE_GLOBE", "TXT_KEY_MAP_OPTION_WORLD_SHAPE_GLOBE_HELP" },
		},
		DefaultValue = 1,
		SortPriority = -200,
	};
	GlobeMaps.Option = highest + 1;
	return info;
end

-- True when the player chose a globe for this map
function GlobeMaps.Chosen()
	if GlobeMaps.IsChosen == nil then
		GlobeMaps.IsChosen = false;
		if script.GetMapScriptInfo and Map.BecomeGlobe then
			pcall(MapScriptInfo);
			GlobeMaps.IsChosen = GlobeMaps.Option ~= nil and Map.GetCustomOption(GlobeMaps.Option) == 2;
		end
	end
	return GlobeMaps.IsChosen;
end

-- The globe whose number of cells is nearest the flat map's number of plots
function GlobeMaps.SizeFor(width, height)
	local n = math.floor(math.sqrt((width * height - 2) / 10) + 0.5);
	return math.max(MIN_N, math.min(MAX_N, n));
end

local function MapInitData(worldSize)
	local data = script.GetMapInitData and script.GetMapInitData(worldSize) or nil;
	if not GlobeMaps.Chosen() then
		return data;
	end
	data = data or {};
	local world = GameInfo.Worlds[worldSize];
	local n = GlobeMaps.SizeFor(data.Width or world.GridWidth, data.Height or world.GridHeight);
	data.Width, data.Height, data.WrapX, data.WrapY = 5 * n, 3 * n + 7, true, false;
	print(string.format("Globe chosen: GP(%d,0) on a grid of %d x %d", n, data.Width, data.Height));
	return data;
end

-- GenerateMap calls this when the land, its rivers and its features are done
function GlobeMaps.Finish()
	if not GlobeMaps.Chosen() then
		return;
	end
	local width = Map.GetGridSize();
	if not Map.BecomeGlobe(width / 5) then
		print("The map could not become a globe; it stays flat");
		return;
	end
	Map.RecalculateAreas();
	AddRivers();
	-- flood plains follow rivers, so they are chosen again
	local floodPlains = FeatureTypes.FEATURE_FLOOD_PLAINS;
	for _, plot in Plots() do
		if plot:GetFeatureType() == floodPlains and not plot:CanHaveFeature(floodPlains) then
			plot:SetFeatureType(FeatureTypes.NO_FEATURE, -1);
		elseif plot:GetFeatureType() == FeatureTypes.NO_FEATURE and plot:CanHaveFeature(floodPlains) then
			plot:SetFeatureType(floodPlains, -1);
		end
	end
	Map.RecalculateAreas();
end

-- Scripts define GetMapInitData and GetMapScriptInfo after this file: keep theirs, and answer for them.
local answer = { GetMapScriptInfo = MapScriptInfo, GetMapInitData = MapInitData };
local meta = getmetatable(_G) or {};
local oldNew, oldIndex = meta.__newindex, meta.__index;
for name in pairs(answer) do
	script[name] = rawget(_G, name);
	rawset(_G, name, nil);
end
meta.__newindex = function(t, k, v)
	if answer[k] then
		script[k] = v;
	elseif type(oldNew) == "function" then
		oldNew(t, k, v);
	else
		rawset(oldNew or t, k, v);
	end
end
meta.__index = function(t, k)
	if answer[k] then
		if k == "GetMapInitData" and not script[k] and not GlobeMaps.Chosen() then
			return nil;
		end
		return script[k] and answer[k] or (k == "GetMapInitData" and answer[k]) or nil;
	elseif type(oldIndex) == "function" then
		return oldIndex(t, k);
	elseif oldIndex then
		return oldIndex[k];
	end
end
setmetatable(_G, meta);
