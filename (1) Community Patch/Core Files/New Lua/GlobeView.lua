-- GlobeView.lua
-- On a globe the map is stored as a flat net with cuts, and the engine looks for a unit's movement range on that net. This
-- adds the plots across a cut.

include("FLuaVector");

if not Map.IsGlobe or not Map.IsGlobe() then return; end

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
	local function Send(x, y, attack)
		local hex = ToHexFromGrid(Vector2(x, y));
		Events.AddUnitMoveHexRangeHex(hex.x, hex.y, 0, attack, rangeUnit);
	end
	local function Add(plot, attack)
		if sent[plot:GetPlotIndex()] then return; end
		sent[plot:GetPlotIndex()] = true;
		Send(plot:GetX(), plot:GetY(), attack);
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

	-- the plots in the gaps that show these ones, so that the border does not follow the cut
	for index in pairs(sent) do
		local plot = Map.GetPlotByIndex(index);
		if not plot:IsVisibleEnemyUnit(rangeOwner) then
			local other = { Map.GetGlobeStandIns(plot:GetX(), plot:GetY()) };
			for i = 1, #other, 2 do Send(other[i], other[i + 1], false); end
		end
	end
end);
