-- World Shape: Flat or Globe, beside the map's type and size on the setup screens. SetCivNames.lua, a window that every
-- setup screen has inside it, loads this into that screen. The choice is the game option GAMEOPTION_GLOBE;
-- CvMap::PlanGlobe in the DLL reads it and has the last word on whether a map can be a globe.
include("GlobeMaps");

local OPTION = "GAMEOPTION_GLOBE";
-- The option's values: 0 flat, 1 a globe of the map's size, more a globe of that size whatever the map's: 10 n^2 + 2 tiles.
local BIG = { { 40, "TXT_KEY_WORLD_SHAPE_GIANT" }, { 45, "TXT_KEY_WORLD_SHAPE_LARGEST" } };
local g_pullDown, g_fixed, g_label;	-- the choice this screen shows, the words in its place for a map that has none, its name
local g_scripts = {};	-- file name -> what a map script says of its map, see ReadScript
local g_shown;

-- The makers of land, terrain and start places. They are for a running game, and no script needs them to tell its
-- grid, so here they are left out; scripts change functions in the tables they make, so those are there.
local GAME_FILES, GAME_TABLES = {}, { "MultilayeredFractal", "FractalWorld", "TerrainGenerator", "FeatureGenerator", "AssignStartingPlots" };
-- a table in which every name is a function or another such table
local ANYTHING = {};
setmetatable(ANYTHING, { __index = function() return ANYTHING; end, __call = function() return ANYTHING; end });
for _, name in ipairs({ "mapgenerator", "fractalworld", "multilayeredfractal", "terraingenerator", "featuregenerator", "islandmaker", "assignstartingplots", "mapmakerutilities", "naturalwondersmethods", "vpui_core", "cpk.lua", "cpk" }) do GAME_FILES[name] = true; end

local SCREEN = debug.getfenv(function() end);	-- the globals of this screen; the front end has no _G and no getfenv

-- Runs a function of a map script with the script's own globals, and then puts this screen's back: whatever the function
-- made or changed goes to the script's. Returns what pcall does.
local function Inside(globals, action, ...)
	local before = {};
	for name, value in pairs(SCREEN) do before[name] = value; end
	for name, value in pairs(globals) do SCREEN[name] = value; end
	local ok, result = pcall(action, ...);
	for name, value in pairs(SCREEN) do
		if before[name] ~= value then globals[name] = value; end
	end
	for name in pairs(globals) do SCREEN[name] = before[name]; end
	return ok, result;
end

-- Runs a map script's file, not the script: only its functions get defined, away from this screen's own. Returns its
-- globals, with GetMapInitData if it has one (else the game takes the size's own grid, wrapping from east to west), or
-- nil if the file cannot be read here.
local function ReadScript(file)
	local own = { rolled = false };
	local defaults = {};
	for row in DB.Query("select OptionID, DefaultValue from MapScriptOptions where FileName = ?", file) do
		defaults[tonumber(row.OptionID)] = row.DefaultValue;
	end
	local map = setmetatable({}, { __index = function() return function() return 0; end; end });
	map.GetCustomOption = function(id)
		local value = PreGame.GetMapOption(id);
		if value ~= nil and value ~= -1 then return value; end
		return defaults[id];
	end
	map.Rand = function() own.rolled = true; return 0; end
	local include = include;
	local globals = { Map = map, CPK = ANYTHING };
	globals.GameInfoTypes = setmetatable({}, { __index = function(_, name) local size = GameInfo.Worlds[name]; return size and size.ID or -1; end });
	globals.VP = setmetatable({ GameInfoTypes = globals.GameInfoTypes, GameInfoCache = GameInfo }, getmetatable(ANYTHING));
	globals.include = function(name)
		if not GAME_FILES[string.lower(Path.GetFileNameWithoutExtension(name))] then return include(name); end
	end
	for _, name in ipairs(GAME_TABLES) do globals[name] = {}; end
	-- include takes a pattern and the first file whose path has it, so it gets the whole path
	local ok = Inside(globals, include, (string.gsub(string.gsub(file, "/", "\\"), "%W", "%%%0")));
	if not (ok and globals.GetMapScriptInfo) then return nil; end	-- every map script has this one
	own.globals = globals;
	return own;
end

-- What the map chosen now can be: { can = may it be a globe, tiles = tiles when flat, globe = tiles of the globe,
-- why = text key for a map that has to stay flat }. Without tiles the number cannot be known before the game starts.
local function Look()
	if PreGame.IsRandomMapScript() then return { can = true, maybe = true }; end
	local file = PreGame.GetMapScript();
	if Path.UsesExtension(file, ".Civ5Map") then
		local drawn = UI.GetMapPreview(file);
		return { can = false, why = "TXT_KEY_WORLD_SHAPE_DRAWN", tiles = drawn and drawn.Width and drawn.Width * drawn.Height };
	end
	if g_scripts[file] == nil then g_scripts[file] = ReadScript(file) or false; end
	local script = g_scripts[file];
	if not script then return { can = true, maybe = true }; end
	local size = GameInfo.Worlds[PreGame.GetWorldSize()] or GameInfo.Worlds[0];
	local w, h, flat = size.GridWidth, size.GridHeight, false;
	script.rolled = false;
	if script.globals.GetMapInitData then
		local ok, data = Inside(script.globals, script.globals.GetMapInitData, size.ID);
		if not ok then return { can = true, maybe = true }; end
		if type(data) == "table" then
			flat = not data.WrapX;
			w, h = data.Width or w, data.Height or h;
		end
	end
	local look = { can = not flat, why = flat and "TXT_KEY_WORLD_SHAPE_NO_WRAP" or nil };
	if not script.rolled and not PreGame.IsRandomWorldSize() then look.tiles, look.globe = w * h, GlobeMaps.CellsFor(w, h); end
	return look;
end

local function Text(key, tiles)
	if tiles then return Locale.ConvertTextKey("TXT_KEY_WORLD_SHAPE_TILES", Locale.ConvertTextKey(key), Locale.ToNumber(tiles, "#,###")); end
	return Locale.ConvertTextKey(key);
end

local function Choose(value)
	PreGame.SetGameOption(OPTION, value);
	g_shown = nil;
end

-- everything the row depends on: a change to any of it draws the row anew
local function Now()
	local parts = { tostring(PreGame.IsRandomMapScript()), PreGame.GetMapScript(), tostring(PreGame.IsRandomWorldSize()), PreGame.GetWorldSize(), tostring(PreGame.GetGameOption(OPTION)) };
	for i = 1, 20 do parts[#parts + 1] = tostring((PreGame.GetMapOption(i))); end
	return table.concat(parts, "|");
end

local function Draw()
	local look = Look();
	local value = PreGame.GetGameOption(OPTION) or 0;
	local flat = Text("TXT_KEY_WORLD_SHAPE_FLAT", look.tiles);
	local choices = { { 0, flat }, { 1, Text("TXT_KEY_WORLD_SHAPE_GLOBE", look.globe) } };
	for _, big in ipairs(BIG) do
		local tiles = 10 * big[1] * big[1] + 2;
		if tiles > (look.globe or 0) then choices[#choices + 1] = { big[1], Text(big[2], tiles) }; end
	end
	local chosen = value > 0 and choices[2][2] or flat;	-- a size the list leaves out: the map's own is as large
	local tip = Locale.ConvertTextKey(look.why or (look.maybe and "TXT_KEY_WORLD_SHAPE_MAYBE") or "TXT_KEY_WORLD_SHAPE_HELP");
	if look.can then tip = tip .. "[NEWLINE][NEWLINE]" .. Locale.ConvertTextKey("TXT_KEY_WORLD_SHAPE_BIG_HELP"); end
	g_pullDown:ClearEntries();
	for _, choice in ipairs(choices) do
		if choice[1] == value then chosen = choice[2]; end
		local entry = {};
		g_pullDown:BuildEntry("InstanceOne", entry);
		entry.Button:SetText(choice[2]);
		entry.Button:RegisterCallback(Mouse.eLClick, function() Choose(choice[1]); end);
	end
	g_pullDown:CalculateInternals();
	local button = g_pullDown:GetButton();
	button:SetText(look.can and chosen or flat);
	g_pullDown:SetHide(not look.can);
	g_fixed:SetHide(look.can);
	g_fixed:SetText(flat);
	g_fixed:SetToolTipString(tip);
	g_label:SetToolTipString(tip);	-- not on the choice itself: it would lie over the open list
end

-- Into the screen: beside the size on the basic one, else as a row of the list with the map's type and size. A network
-- game keeps the check box, whose changes the host sends to everyone.
local g_sizePicture, g_choices;
LuaEvents.WorldShapePlace(function(sizePicture, choices) g_sizePicture, g_choices = sizePicture, choices; end);

local function Place()
	if PreGame.IsMultiplayerGame() and not PreGame.IsHotSeatGame() then return; end
	local home = g_sizePicture;
	local part = Controls.BasicShape;
	if home then
		g_pullDown, g_fixed, g_label = Controls.BasicPullDown, Controls.BasicFixed, Controls.BasicLabel;
	else
		home, part = g_choices, Controls.AdvancedShape;
		if not home then return; end
		g_pullDown, g_fixed, g_label = Controls.AdvancedPullDown, Controls.AdvancedFixed, Controls.AdvancedLabel;
	end
	part:ChangeParent(home);
	part:SetHide(false);
	if part == Controls.AdvancedShape then
		home:CalculateSize();
		home:ReprocessAnchoring();
	end
end

-- the screens say nothing when a map or a size is chosen, so look
ContextPtr:SetUpdate(function()
	if not g_pullDown then Place(); end
	if not g_pullDown then return; end
	local now = Now();
	if now ~= g_shown then
		g_shown = now;
		Draw();
	end
end);
