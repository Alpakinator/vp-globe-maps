-- Reads one map script for WorldShape.lua. Every screen has globals of its own, and this one is loaded anew for each
-- script, so what a script defines is in nobody's way. It goes without the debug library, which is off in a player's game.

-- The makers of land, terrain and start places. They are for a running game, and no script needs them to tell its
-- grid, so here they are left out; scripts change functions in the tables they make, so those are there.
local GAME_FILES = {};
-- a table in which every name is a function or another such table
local ANYTHING = {};
setmetatable(ANYTHING, { __index = function() return ANYTHING; end, __call = function() return ANYTHING; end });
for _, name in ipairs({ "mapgenerator", "fractalworld", "multilayeredfractal", "terraingenerator", "featuregenerator", "islandmaker", "assignstartingplots", "mapmakerutilities", "naturalwondersmethods", "vpui_core", "cpk.lua", "cpk" }) do GAME_FILES[name] = true; end

local file, give;
LuaEvents.WorldShapeScript(function(name, take) file, give = name, take; end);

-- Runs the script's file, not the script: only its functions get defined. Gives { init = its GetMapInitData, if it has
-- one (else the game takes the size's own grid, wrapping from east to west), rolled = whether that used a random number }.
local function Read()
	local own = { rolled = false };
	local defaults = {};
	for row in DB.Query("select OptionID, DefaultValue from MapScriptOptions where FileName = ?", file) do
		defaults[tonumber(row.OptionID)] = row.DefaultValue;
	end
	Map = setmetatable({}, { __index = function() return function() return 0; end; end });
	Map.GetCustomOption = function(id)
		local value = PreGame.GetMapOption(id);
		if value ~= nil and value ~= -1 then return value; end
		return defaults[id];
	end
	Map.Rand = function() own.rolled = true; return 0; end
	CPK = ANYTHING;
	GameInfoTypes = setmetatable({}, { __index = function(_, name) local size = GameInfo.Worlds[name]; return size and size.ID or -1; end });
	VP = setmetatable({ GameInfoTypes = GameInfoTypes, GameInfoCache = GameInfo }, getmetatable(ANYTHING));
	MultilayeredFractal, FractalWorld, TerrainGenerator, FeatureGenerator, AssignStartingPlots = {}, {}, {}, {}, {};
	local load = include;
	include = function(name)
		if not GAME_FILES[string.lower(Path.GetFileNameWithoutExtension(name))] then return load(name); end
	end
	-- include takes a pattern and the first file whose path has it, so it gets the whole path
	local ok = pcall(load, (string.gsub(string.gsub(file, "/", "\\"), "%W", "%%%0")));
	if not (ok and GetMapScriptInfo) then return; end	-- every map script has this one
	local init = GetMapInitData;
	if init then own.init = function(size) return pcall(init, size); end; end
	give(own);
end
if file then Read(); end
