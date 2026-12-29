-------------------------------------------------------------------------------
--	FILE:	 GlobeMaps.lua
--	PURPOSE: The game option "Globe": the map a script made is laid around a globe. Included by MapGenerator.lua.
--	         With the option on, and when the script's world wraps from east to west, the game gives the script a flat
--	         grid of the globe's size (CvGame::InitMap). The script makes its land on it as always. Then, before start
--	         positions are chosen, every cell of the globe takes the land at its longitude and latitude, and rivers
--	         run again on the round ground.
-------------------------------------------------------------------------------

GlobeMaps = {};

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
