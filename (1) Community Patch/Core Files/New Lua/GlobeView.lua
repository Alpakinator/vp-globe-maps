-- GlobeView.lua
-- On a globe the map is stored as a flat net with cuts. The cuts run through the middle of cells: half of such a cell lies
-- on the net, the other half is shown by stand-ins across the cut, plots in the gaps that take after it. The engine draws
-- its marks on the net, so here a mark on a cell goes on its stand-ins too, and a unit's movement range, which the engine
-- looks for on the net, gets the plots beyond a cut.

include("FLuaVector");

if not Map.IsGlobe or not Map.IsGlobe() then return; end

-------------------------------------------------------------------------------
-- Every script has its own object for Events.SerialEventHexHighlight, and a listener is not told the style of a mark. So the
-- calls themselves are taken: each script's object gets a call that marks the stand-ins as well.
local marked = {};
local function WithStandIns(call)
	return function(event, hex, ...)
		call(event, hex, ...);
		if type(hex) == "number" or not hex then return; end
		local other = { Map.GetGlobeStandIns(ToGridFromHex(hex.x, hex.y)) };  -- none for a stand-in and away from the cuts
		for i = 1, #other, 2 do
			call(event, ToHexFromGrid(Vector2(other[i], other[i + 1])), ...);
		end
	end
end

local function TakeHighlights()
	if not debug or not debug.getregistry then return; end
	local seen = {};
	for _, value in pairs(debug.getregistry()) do
		local env = type(value) == "function" and debug.getfenv(value);
		if type(env) == "table" and not seen[env] then
			seen[env] = true;
			local events = env.Events;
			local event = type(events) == "table" and events.SerialEventHexHighlight;
			local meta = type(event) == "table" and debug.getmetatable(event);
			if meta and meta.__call and not marked[meta] then
				marked[meta] = meta.__call;
				meta.__call = WithStandIns(meta.__call);
			end
		end
	end
end
TakeHighlights();
Events.LoadScreenClose.Add(TakeHighlights);  -- the scripts loaded after this one

ContextPtr:SetShutdown(function()
	for meta, call in pairs(marked) do meta.__call = call; end
	marked = {};
end);

-------------------------------------------------------------------------------
local rangeOwner, rangeUnit = -1, -1;
local rangeSent = nil;  -- the plots the engine has sent since StartUnitMoveHexRange

-------------------------------------------------------------------------------
-- The engine looks for the movement range on the net and misses what lies across a cut: add it.
Events.ShowMovementRange.Add(function(player, unit)
	rangeOwner, rangeUnit = player or -1, unit or -1;
end);

Events.StartUnitMoveHexRange.Add(function()
	rangeSent = {};
end);

Events.AddUnitMoveHexRangeHex.Add(function(i, j)
	if rangeSent then
		local plot = Map.GetPlot(ToGridFromHex(i, j));
		if plot then rangeSent[plot:GetPlotIndex()] = true; end
	end
end);

Events.EndUnitMoveHexRange.Add(function()
	local sent = rangeSent;
	rangeSent = nil;
	local player = Players[rangeOwner];
	local unit = player and player:GetUnitByID(rangeUnit);
	if not sent or not unit then return; end

	local fights = unit:IsCombatUnit() and not unit:IsRanged();
	local function Add(plot, attack)
		if sent[plot:GetPlotIndex()] then return; end
		sent[plot:GetPlotIndex()] = true;
		local hex = ToHexFromGrid(Vector2(plot:GetX(), plot:GetY()));
		Events.AddUnitMoveHexRangeHex(hex.x, hex.y, 0, attack, rangeUnit);
	end
	for _, index in ipairs(Map.GetGlobeUnitRange(rangeOwner, rangeUnit)) do
		local plot = Map.GetPlotByIndex(index);
		Add(plot, false);
		if fights then
			for direction = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
				local beside = Map.PlotDirection(plot:GetX(), plot:GetY(), direction);
				if beside and beside:IsVisibleEnemyUnit(rangeOwner) then Add(beside, true); end
			end
		end
	end
end);
