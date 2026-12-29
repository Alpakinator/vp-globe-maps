-------------------------------------------------------------------------------
--	FILE:	 GlobeMaps.lua
--	PURPOSE: The game option "Globe": the map a script made is laid around a globe. Included by MapGenerator.lua.
--	         With the option on, and when the script's world wraps from east to west, the game gives the script a flat
--	         grid of the globe's size (CvGame::InitMap). The script makes its land on it as always. Then, before start
--	         positions are chosen, every cell of the globe takes the land at its longitude and latitude, and rivers
--	         run again on the round ground.
-------------------------------------------------------------------------------

GlobeMaps = {};

-- GenerateMap calls this when the land and its features are done
function GlobeMaps.Finish()
	local n = Map.GetPlannedGlobe and Map.GetPlannedGlobe() or 0;
	if n == 0 then
		return;
	end
	if not Map.BecomeGlobe(n) then
		print("The map could not become a globe; it stays flat");
		return;
	end
	print(string.format("The map is a globe now: GP(%d,0)", n));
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
