-------------------------------------------------------------------------------
--	FILE:	 GlobeMaps.lua
--	PURPOSE: The game option "Globe": the map a script made is laid around a globe. Included by MapGenerator.lua.
--	         With the option on, and when the script's world wraps from east to west, the game gives the script a flat
--	         grid of the globe's size (CvGame::InitMap). The script makes its land on it as always. Then, before start
--	         positions are chosen, every cell of the globe takes the land at its longitude and latitude, and rivers
--	         run again on the round ground.
-------------------------------------------------------------------------------

GlobeMaps = {};

-- the tiles of the globe a flat map of this size turns into, as CvMap::PlanGlobe plans it
function GlobeMaps.CellsFor(width, height)
	local n = math.min(math.max(math.floor(math.sqrt(math.max(0, width * height - 2) / 10) + 0.5), 8), 40);
	return 10 * n * n + 2;
end

-------------------------------------------------------------------------------
-- Start places, resources, natural wonders and city states keep their distances with these helpers of
-- MapmakerUtilities.lua, which count along the rows of the grid. On a globe the way leads from neighbour to neighbour.
-------------------------------------------------------------------------------
local function OnGlobe()
	return Map.GetGlobeSize and Map.GetGlobeSize() > 0;
end

-- the cells minR to maxR steps away, nearest first, with their distance
local function Circle(plot, minR, maxR)
	if not maxR then minR, maxR = 1, minR; end
	local found, seen, ring = {}, { [plot:GetPlotIndex()] = true }, { plot };
	for radius = 1, maxR do
		local nextRing = {};
		for _, from in ipairs(ring) do
			for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
				local to = Map.PlotDirection(from:GetX(), from:GetY(), dir);
				if to and not seen[to:GetPlotIndex()] then
					seen[to:GetPlotIndex()] = true;
					nextRing[#nextRing + 1] = to;
					if radius >= minR then found[#found + 1] = { to, radius }; end
				end
			end
		end
		ring = nextRing;
	end
	return found;
end

-- the smallest rectangle of the grid that holds every cell with this id; the widest empty stretch of columns is left out
local function Boundaries(id, getId)
	local W, H = Map.GetGridSize();
	local column, south, north = {}, H, -1;
	for i = 0, Map.GetNumPlots() - 1 do
		local plot = Map.GetPlotByIndex(i);
		if plot[getId](plot) == id and not Map.IsVoidPlot(plot:GetX(), plot:GetY()) then
			column[plot:GetX()] = true;
			south, north = math.min(south, plot:GetY()), math.max(north, plot:GetY());
		end
	end
	if north < 0 then return { 0, -1, 0, -1, 0, 0, false, false }; end
	local gapStart, gapLength, run = 0, 0, 0;
	for i = 0, 2 * W - 1 do
		run = column[i % W] and 0 or run + 1;
		if run > gapLength and run < W then gapStart, gapLength = i - run + 1, run; end
	end
	if gapLength == 0 then return { 0, south, W - 1, north, W, north - south + 1, false, false }; end
	local west, east = (gapStart + gapLength) % W, (gapStart - 1) % W;
	return { west, south, east, north, W - gapLength, north - south + 1, east < west, false };
end

function GlobeMaps.TeachDistances()
	if GlobeMaps.taught then return; end
	GlobeMaps.taught = true;
	local plots, coordinates = Plot_GetPlotsInCircle, Plot_GetPlotCoordinatesInCircle;
	if plots then
		function Plot_GetPlotsInCircle(plot, minR, maxR)
			if not OnGlobe() then return plots(plot, minR, maxR); end
			local found, i = Circle(plot, minR, maxR), 0;
			return function()
				i = i + 1;
				if found[i] then return found[i][1], found[i][2]; end
			end;
		end
	end
	if coordinates then
		function Plot_GetPlotCoordinatesInCircle(plot, minR, maxR)
			if not OnGlobe() then return coordinates(plot, minR, maxR); end
			local found, i = Circle(plot, minR, maxR), 0;
			return function()
				i = i + 1;
				if found[i] then return found[i][1]:GetX(), found[i][1]:GetY(), found[i][2]; end
			end;
		end
	end
	local script = getfenv(1);  -- not _G: a map script has its functions in an environment of its own
	for name, getId in pairs({ ObtainLandmassBoundaries = "GetArea", GetAreaBoundaries = "GetArea",
	                           GetLandmassBoundaries = "GetLandmass", GetContinentBoundaries = "GetContinent" }) do
		local flat = script[name];
		if flat then
			script[name] = function(id)
				if not OnGlobe() then return flat(id); end
				return Boundaries(id, getId);
			end;
		end
	end
	-- Communitu_79a finds its continents and deserts with area maps of its own, to give each a style of ground. They fill the
	-- grid row by row; on a globe they go from neighbour to neighbour, and the void plots are one area for themselves.
	local areaMap, area = script.PWAreaMap, script.PWArea;
	if areaMap and area then
		local flat = areaMap.DefineAreas;
		function areaMap:DefineAreas(match)
			if not OnGlobe() then return flat(self, match); end
			self.areaList = {};
			local function Add(x, y, isMatch)
				local new = area:New(#self.areaList + 1, x, y, isMatch);
				self.areaList[new.id] = new;
				return new;
			end
			local matches, void = {}, nil;
			for i = 0, self.width * self.height - 1 do
				local x, y = self:GetXYFromIndex(i);
				self.data[i] = 0;
				matches[i] = match(x, y);
				if Map.IsVoidPlot(x, y) then
					void = void or Add(x, y, matches[i]);
					void.size = void.size + 1;
					self.data[i] = void.id;
				end
			end
			for i = 0, self.width * self.height - 1 do
				if self.data[i] == 0 then
					local x, y = self:GetXYFromIndex(i);
					local new = Add(x, y, matches[i]);
					local queue = { i };
					self.data[i] = new.id;
					local k = 1;
					while queue[k] do
						x, y = self:GetXYFromIndex(queue[k]);
						for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
							local to = Map.PlotDirection(x, y, dir);
							local j = to and to:GetPlotIndex();
							if j and self.data[j] == 0 and matches[j] == new.trueMatch then
								self.data[j] = new.id;
								queue[#queue + 1] = j;
							end
						end
						k = k + 1;
					end
					new.size = #queue;
				end
			end
		end
	end
	-- the hills it remembers as mountains were those of the flat map
	if script.MG and script.MG.mountainPasses then script.MG.mountainPasses = {}; end
end

-------------------------------------------------------------------------------
-- Rivers. A corner is a place where three cells meet; a river runs from corner to corner along the sides of the cells.
-- Everything here works with neighbours and corners only, so the cuts of the net and the twelve five-sided cells need no
-- care. Water finds its way from the sea upwards: every corner on land learns its cheapest way down to the sea, where
-- mountains and hills are dear. The rivers then follow these ways from their springs, and two that meet run on as one.
-------------------------------------------------------------------------------
function GlobeMaps.AddRivers()
	local rand = Map.Rand;
	-- the neighbours of every cell in clockwise order, a five-sided cell has one less
	local ring, ringDir, cost, land = {}, {}, {}, {};
	for _, plot in Plots() do
		local i, x, y = plot:GetPlotIndex(), plot:GetX(), plot:GetY();
		local r, d = {}, {};
		for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
			local other = Map.PlotDirection(x, y, dir);
			if other then
				r[#r + 1] = other:GetPlotIndex();
				d[#d + 1] = dir;
			end
		end
		ring[i], ringDir[i] = r, d;
		land[i] = not plot:IsWater();
		cost[i] = plot:IsMountain() and 5 or plot:IsHills() and 2.5 or 1;
	end

	-- the corners, and the sides between them: a side lies between two land cells
	local function Key(a, b, c)
		if a > b then a, b = b, a; end
		if b > c then b, c = c, b; end
		if a > b then a, b = b, a; end
		return a * 1e10 + b * 1e5 + c;
	end
	local corners, order = {}, {};
	local function Corner(a, b, c)
		local key = Key(a, b, c);
		local v = corners[key];
		if not v then
			v = { sides = {}, sea = not (land[a] and land[b] and land[c]), cells = { a, b, c },
			      cost = (cost[a] + cost[b] + cost[c]) / 3 + rand(100, "Globe river bed") / 60 };
			corners[key] = v;
			order[#order + 1] = v;
		end
		return v;
	end
	for _, plot in Plots() do
		local i = plot:GetPlotIndex();
		local r = ring[i];
		if land[i] and #r > 2 then
			for k = 1, #r do
				local before, at, after = r[(k - 2) % #r + 1], r[k], r[k % #r + 1];
				if land[at] and i < at then
					local from, to = Corner(i, before, at), Corner(i, at, after);
					-- clockwise around cell i a side runs from "from" to "to"
					table.insert(from.sides, { to = to, plot = plot, dir = ringDir[i][k], clockwise = true });
					table.insert(to.sides, { to = from, plot = plot, dir = ringDir[i][k], clockwise = false });
				end
			end
		end
	end

	-- from the sea upwards, the nearest corner first (a binary heap)
	local heap, size = {}, 0;
	local function Push(v)
		size = size + 1;
		local k = size;
		local e = { v.far, v };
		while k > 1 do
			local up = math.floor(k / 2);
			if heap[up][1] <= e[1] then break; end
			heap[k] = heap[up];
			k = up;
		end
		heap[k] = e;
	end
	local function Pop()
		local top, e = heap[1], heap[size];
		heap[size] = nil;
		size = size - 1;
		if size > 0 then
			local k = 1;
			while true do
				local c = k * 2;
				if c > size then break; end
				if c < size and heap[c + 1][1] < heap[c][1] then c = c + 1; end
				if heap[c][1] >= e[1] then break; end
				heap[k] = heap[c];
				k = c;
			end
			heap[k] = e;
		end
		return top[1], top[2];
	end
	for _, v in ipairs(order) do
		if v.sea then
			v.far, v.steps = 0, 0;
			Push(v);
		end
	end
	while size > 0 do
		local far, v = Pop();
		if far == v.far then
			for _, side in ipairs(v.sides) do
				local up = side.to;
				local d = far + up.cost;
				if not up.sea and (not up.far or d < up.far) then
					up.far, up.steps = d, v.steps + 1;
					up.down = { to = v, plot = side.plot, dir = side.dir, clockwise = not side.clockwise };
					Push(up);
				end
			end
		end
	end

	-- the springs: as in AddRivers, mountains and hills first, then anywhere on dry land
	local rivers, edges = 0, 0;
	local function Run(plot)
		local i = plot:GetPlotIndex();
		local r = ring[i];
		local best;
		for k = 1, #r do
			local v = corners[Key(i, r[k], r[k % #r + 1])];
			if v and v.far and not v.river and (not best or v.far > best.far) then best = v; end
		end
		if not best or best.steps < 3 then return; end
		rivers = rivers + 1;
		local v = best;
		while v.down and not v.river do
			v.river = true;
			v.down.plot:SetGlobeRiverEdge(v.down.dir, true, v.down.clockwise);
			edges = edges + 1;
			v = v.down.to;
		end
	end
	local perEdge = GameDefines["PLOTS_PER_RIVER_EDGE"];
	local function High(plot) return plot:IsHills() or plot:IsMountain(); end
	local function Few(plot)
		local area = plot:Area();
		return area:GetNumRiverEdges() < area:GetNumTiles() / perEdge + 1;
	end
	local passes = {
		High,
		function(plot) return not plot:IsCoastalLand() and rand(8, "Globe rivers") == 0; end,
		function(plot) return High(plot) and Few(plot); end,
		Few,
	};
	for pass, wanted in ipairs(passes) do
		local part = pass <= 2 and 1 or 2;
		local riverRange = GameDefines["RIVER_SOURCE_MIN_RIVER_RANGE"] / part;
		local seaRange = GameDefines["RIVER_SOURCE_MIN_SEAWATER_RANGE"] / part;
		for _, plot in Plots() do
			if land[plot:GetPlotIndex()] and wanted(plot) and not Map.FindWater(plot, riverRange, true) and
			   not Map.FindWater(plot, seaRange, false) then
				Run(plot);
			end
		end
	end
	print(string.format("Globe: %d rivers with %d edges", rivers, edges));
end

-------------------------------------------------------------------------------
-- GenerateMap calls this before the first step. FractalWorld and MultilayeredFractal slide a finished world up or down until
-- its emptiest rows lie at the top and bottom edge. A globe has no such edge, and what is slid out over one pole would come in
-- at the other, so a whole world stays where it is. Sliding it east or west only turns the globe.
-------------------------------------------------------------------------------
function GlobeMaps.Begin()
	if not Map.GetPlannedGlobe or Map.GetPlannedGlobe() == 0 then return; end
	local script = getfenv(1);
	local gridWidth, gridHeight = Map.GetGridSize();
	-- FractalWorld's continents are a fractal of the whole world, which is drawn on the sphere: they need no care at the poles
	local continents = script.FractalWorld and script.FractalWorld.InitFractal;
	if continents then
		function script.FractalWorld:InitFractal(...)
			continents(self, ...);
			GlobeMaps.continents = self.continentsFrac;
		end
	end
	for _, name in ipairs({ "FractalWorld", "MultilayeredFractal" }) do
		local maker = script[name];
		local flat = maker and maker.DetermineYShift;
		if flat then
			function maker:DetermineYShift(width, height)
				-- MultilayeredFractal does it for each region it makes; one that is only a part of the world has edges
				if width and (width < gridWidth or height < gridHeight) then return flat(self, width, height); end
				return 0;
			end
		end
	end
end

-------------------------------------------------------------------------------
-- Land that a script made with means of its own (regions, plates, its own noise) ends at the top and bottom row of the flat
-- map: at a pole it is squeezed into wedges or cut off by a strip of sea. Here the cap around each pole is made anew. The land
-- and the sea around it grow into it from all sides, with some chance, until the cap has its surroundings' share of land. The
-- new ground is like the script's own ground nearby. Runs before rivers, start places and resources.
-------------------------------------------------------------------------------
local CAP_LATITUDE, BELT_LATITUDE = 66, 54;  -- the cap that is made anew, and the belt it follows
local SHAPE, DETAIL = 0.4, 0.35;  -- how much chance goes into the course of its coasts (more makes islands) and into their detail

function GlobeMaps.MendPole(sign, shapes, details)
	local rand = Map.Rand;
	local cap, belt, donors, beltLand = {}, 0, {}, 0;
	local capSea, capIce = 0, 0;
	local height = {};  -- 1 land, 0 sea, in between inside the cap
	local ice = FeatureTypes.FEATURE_ICE;
	for _, plot in Plots() do
		local x, y = plot:GetX(), plot:GetY();
		if not Map.IsVoidPlot(x, y) then
			local _, _, z = Map.GetGlobeCellPosition(x, y);
			local latitude = math.deg(math.asin(math.max(-1, math.min(1, z * sign))));
			if latitude >= BELT_LATITUDE - 10 then
				local land = not plot:IsWater();
				local i = plot:GetPlotIndex();
				height[i] = land and 1 or 0;
				if latitude >= CAP_LATITUDE then
					cap[#cap + 1] = { plot = plot, index = i, land = land, chance = (SHAPE * shapes:GetHeight(x, y) + DETAIL * details:GetHeight(x, y)) / 255 };
					if not land then
						capSea = capSea + 1;
						if plot:GetFeatureType() == ice then capIce = capIce + 1; end
					end
				elseif latitude >= BELT_LATITUDE then
					belt = belt + 1;
					if land then beltLand = beltLand + 1; end
				end
				if land and latitude >= BELT_LATITUDE then
					local feature = plot:GetFeatureType();
					if feature == FeatureTypes.FEATURE_FLOOD_PLAINS then feature = FeatureTypes.NO_FEATURE; end
					donors[#donors + 1] = { latitude = latitude, plotType = plot:GetPlotType(), terrain = plot:GetTerrainType(), feature = feature };
				end
			end
		end
	end
	local wanted = math.floor(#cap * beltLand / math.max(1, belt) + 0.5);
	-- all sea around: whatever lies at the pole is an island and whole
	if beltLand < belt * 0.05 or #donors == 0 then return 0; end

	-- how much of a cell's surroundings is land, however far away: the mean of its neighbours, over and over
	for _, cell in ipairs(cap) do
		cell.near = {};
		for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
			local other = Map.PlotDirection(cell.plot:GetX(), cell.plot:GetY(), dir);
			if other then cell.near[#cell.near + 1] = other:GetPlotIndex(); end
		end
		height[cell.index] = beltLand / belt;
	end
	for _ = 1, 4 * math.ceil(math.sqrt(#cap)) do
		for _, cell in ipairs(cap) do
			local sum = 0;
			for _, i in ipairs(cell.near) do sum = sum + (height[i] or 0); end
			height[cell.index] = sum / #cell.near;
		end
	end
	for _, cell in ipairs(cap) do
		cell.score = height[cell.index] + cell.chance;
	end
	table.sort(cap, function(a, b)
		if a.score ~= b.score then return a.score > b.score; end
		return a.index < b.index;
	end);

	local changed = 0;
	for k, cell in ipairs(cap) do
		local plot, land = cell.plot, k <= wanted;
		if land ~= cell.land then
			changed = changed + 1;
			plot:SetFeatureType(FeatureTypes.NO_FEATURE, -1);
			if land then
				-- of four places nearby the coldest
				local donor;
				for _ = 1, 4 do
					local d = donors[1 + rand(#donors, "Globe pole ground")];
					if not donor or d.latitude > donor.latitude then donor = d; end
				end
				plot:SetPlotType(donor.plotType, false, false);
				plot:SetTerrainType(donor.terrain, false, false);
				plot:SetFeatureType(donor.feature, -1);
			else
				plot:SetPlotType(PlotTypes.PLOT_OCEAN, false, false);
				plot:SetTerrainType(TerrainTypes.TERRAIN_OCEAN, false, false);
				if capSea > 0 and rand(capSea, "Globe pole ice") < capIce then plot:SetFeatureType(ice, -1); end
			end
		end
	end
	-- the shores of the new land
	if changed > 0 then
		for _, cell in ipairs(cap) do
			if not cell.plot:IsWater() then
				for _, i in ipairs(cell.near) do
					local other = Map.GetPlotByIndex(i);
					if other:GetTerrainType() == TerrainTypes.TERRAIN_OCEAN then other:SetTerrainType(TerrainTypes.TERRAIN_COAST, false, false); end
				end
			end
		end
		for _, cell in ipairs(cap) do
			if cell.plot:GetTerrainType() == TerrainTypes.TERRAIN_OCEAN then
				for _, i in ipairs(cell.near) do
					if not Map.GetPlotByIndex(i):IsWater() then cell.plot:SetTerrainType(TerrainTypes.TERRAIN_COAST, false, false); break; end
				end
			end
		end
	end
	return changed;
end

function GlobeMaps.MendPoles()
	-- some scripts make these continents and never look at them
	if GlobeMaps.continents and GlobeMaps.continents:IsRead() then return; end
	local width, height = Map.GetGridSize();
	local shapes = Fractal.Create(width, height, 3, Map.GetFractalFlags(), -1, -1);
	local details = Fractal.Create(width, height, 5, Map.GetFractalFlags(), -1, -1);
	local north, south = GlobeMaps.MendPole(1, shapes, details), GlobeMaps.MendPole(-1, shapes, details);
	print(string.format("Globe: %d cells made anew at the north pole, %d at the south pole", north, south));
end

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
	GlobeMaps.TeachDistances();
	GlobeMaps.MendPoles();
	Map.RecalculateAreas();
	GlobeMaps.AddRivers();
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
