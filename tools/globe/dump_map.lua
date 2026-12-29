-- Everything draw_globe.py and the map tests need of a finished map, as one table. Runs in the game's Lua or a headless
-- host (c5h run --final-extra). Void plots of a globe are left out. One entry per plot: x, y, plot type, terrain,
-- feature, resource, whether it lies on a river and, on a globe, the cell's unit vector.
local globe = Map.GetGlobeSize and Map.GetGlobeSize() or 0;
local W, H = Map.GetGridSize();
local rows = {};
for i = 0, Map.GetNumPlots() - 1 do
	local p = Map.GetPlotByIndex(i);
	local x, y = p:GetX(), p:GetY();
	if globe == 0 or not Map.IsVoidPlot(x, y) then
		local river = 0;
		if p:IsRiver() then river = 1; end
		local line = string.format("%d %d %d %d %d %d %d", x, y, p:GetPlotType(), p:GetTerrainType(), p:GetFeatureType(), p:GetResourceType(-1), river);
		if globe > 0 then
			line = line .. string.format(" %.6f %.6f %.6f", Map.GetGlobeCellPosition(x, y));
		end
		rows[#rows + 1] = line;
	end
end
local starts = {};
for id = 0, GameDefines.MAX_CIV_PLAYERS - 1 do
	local player = Players[id];
	local plot = player and player:IsEverAlive() and player:GetStartingPlot();
	if plot then starts[#starts + 1] = string.format("%d %d %d %d", id, plot:GetX(), plot:GetY(), player:IsMinorCiv() and 1 or 0); end
end
local features, terrains = {}, {};
for row in GameInfo.Features() do features[tostring(row.ID)] = row.Type; end
for row in GameInfo.Terrains() do terrains[tostring(row.ID)] = row.Type; end
return { globe = globe, width = W, height = H, plots = table.concat(rows, ";"), starts = table.concat(starts, ";"), features = features, terrains = terrains };
