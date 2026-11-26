-------------------------------------------------------------------------------
--	FILE:	 Globe.lua
--	PURPOSE: A Goldberg polyhedron globe (GP(N,0), 10N^2+2 cells, 12 pentagons) for globe maps in Vox Populi.
--	         First-pass generator for testing the game core on a sphere: 3D value noise for land, hills and mountains,
--	         climate from latitude, starts spread by true distance. No rivers, lakes or natural wonders yet.
--	         The plot grid is storage only (see CvGlobeTopology.h): never read geometry from x and y here; ask
--	         Map.PlotDistance, Map.PlotDirection, Map.GetGlobeCellPosition and Map.GetGlobeLatLon.
-------------------------------------------------------------------------------
include("MapGenerator");

-- GP(N,0) per world size: cell counts match the flat sizes' plot counts within 5%
local GLOBE_N = {
	WORLDSIZE_DUEL = 10, WORLDSIZE_TINY = 14, WORLDSIZE_SMALL = 17,
	WORLDSIZE_STANDARD = 20, WORLDSIZE_LARGE = 26, WORLDSIZE_HUGE = 32,
};

function GetMapScriptInfo()
	return {
		Name = "Globe",
		Description = "A round world: hexagons and 12 pentagons on a sphere, no edges.",
		IconIndex = 1,
	}
end

function GetMapInitData(worldSize)
	local world = GameInfo.Worlds[worldSize];
	local N = (world and GLOBE_N[world.Type]) or 20;
	Map.SetGlobe(N);
	return { Width = 5 * N, Height = 2 * N + 1, WrapX = false, WrapY = false };
end

-------------------------------------------------------------------------------
-- cells: every non-void plot with its unit vector and latitude
local g_cells = nil;
local function Cells()
	if g_cells then return g_cells; end
	g_cells = {};
	local W, H = Map.GetGridSize();
	for y = 0, H - 1 do
		for x = 0, W - 1 do
			if not Map.IsVoidPlot(x, y) then
				local px, py, pz = Map.GetGlobeCellPosition(x, y);
				local lat, lon = Map.GetGlobeLatLon(x, y);
				table.insert(g_cells, { plot = Map.GetPlot(x, y), x = x, y = y, px = px, py = py, pz = pz, lat = lat, lon = lon });
			end
		end
	end
	return g_cells;
end

-------------------------------------------------------------------------------
-- 3D value noise on a lattice hashed through a permutation drawn from the map's random stream
local Noise = {};
Noise.__index = Noise;
function Noise.Create(reason)
	local n = setmetatable({ perm = {} }, Noise);
	for i = 0, 255 do n.perm[i] = i; end
	for i = 255, 1, -1 do
		local j = Map.Rand(i + 1, reason);
		n.perm[i], n.perm[j] = n.perm[j], n.perm[i];
	end
	return n;
end
local function smooth(t) return t * t * (3 - 2 * t); end
function Noise:Lattice(ix, iy, iz)
	local p = self.perm;
	return p[(p[(p[ix % 256] + iy) % 256] + iz) % 256] / 255;
end
function Noise:Value(x, y, z)
	local ix, iy, iz = math.floor(x), math.floor(y), math.floor(z);
	local fx, fy, fz = smooth(x - ix), smooth(y - iy), smooth(z - iz);
	local function L(a, b, t) return a + (b - a) * t; end
	local c000, c100 = self:Lattice(ix, iy, iz), self:Lattice(ix + 1, iy, iz);
	local c010, c110 = self:Lattice(ix, iy + 1, iz), self:Lattice(ix + 1, iy + 1, iz);
	local c001, c101 = self:Lattice(ix, iy, iz + 1), self:Lattice(ix + 1, iy, iz + 1);
	local c011, c111 = self:Lattice(ix, iy + 1, iz + 1), self:Lattice(ix + 1, iy + 1, iz + 1);
	return L(L(L(c000, c100, fx), L(c010, c110, fx), fy), L(L(c001, c101, fx), L(c011, c111, fx), fy), fz);
end
-- fractal sum over octaves, about 0..1; freq is lattice cells per unit of sphere radius
function Noise:Fractal(c, freq, octaves)
	local sum, amp, norm = 0, 1, 0;
	local f = freq;
	for o = 1, octaves do
		sum = sum + amp * self:Value(c.px * f + 64, c.py * f + 64, c.pz * f + 64);
		norm = norm + amp;
		amp = amp * 0.5;
		f = f * 2;
	end
	return sum / norm;
end

local function Quantile(values, q)
	local sorted = {};
	for i, v in ipairs(values) do sorted[i] = v; end
	table.sort(sorted);
	return sorted[math.max(1, math.floor(#sorted * q))];
end

-------------------------------------------------------------------------------
local g_land = {};  -- noise values, by cell index

function GeneratePlotTypes()
	print("Globe: plot types");
	local cells = Cells();
	-- void plots: deep water with no neighbours, never part of the game
	local W, H = Map.GetGridSize();
	for y = 0, H - 1 do
		for x = 0, W - 1 do
			if Map.IsVoidPlot(x, y) then
				Map.GetPlot(x, y):SetPlotType(PlotTypes.PLOT_OCEAN, false, false);
			end
		end
	end

	local landNoise = Noise.Create("Globe land");
	local hillNoise = Noise.Create("Globe hills");
	local values = {};
	-- pentagons lean to sea (user, 2026-11-26): less land on and around the 12 pentagons, a bias and not a rule
	local pentagons = {};
	for i, c in ipairs(cells) do
		local deg = 0;
		for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
			if Map.PlotDirection(c.x, c.y, dir) then deg = deg + 1; end
		end
		if deg == 5 then table.insert(pentagons, c); end
	end
	local PENTAGON_SEA_BIAS = { [0] = 0.12, [1] = 0.08, [2] = 0.04 };
	for i, c in ipairs(cells) do
		values[i] = landNoise:Fractal(c, 1.2, 6);  -- low base frequency: a few large continents
		local near = 99;
		for _, q in ipairs(pentagons) do
			local d = Map.PlotDistance(c.x, c.y, q.x, q.y);
			if d < near then near = d; end
		end
		values[i] = values[i] - (PENTAGON_SEA_BIAS[near] or 0);
	end
	local seaLevel = Quantile(values, 0.62);  -- about 38% land
	local landValues = {};
	for i, c in ipairs(cells) do
		g_land[i] = values[i];
		if values[i] >= seaLevel then table.insert(landValues, values[i]); end
	end
	local mountainLevel = Quantile(landValues, 0.95);
	for i, c in ipairs(cells) do
		local v = values[i];
		local t = PlotTypes.PLOT_OCEAN;
		if v >= seaLevel then
			local h = hillNoise:Fractal(c, 5, 3);
			if v >= mountainLevel and h > 0.45 then
				t = PlotTypes.PLOT_MOUNTAIN;
			elseif h > 0.62 then
				t = PlotTypes.PLOT_HILLS;
			else
				t = PlotTypes.PLOT_LAND;
			end
		end
		c.plot:SetPlotType(t, false, false);
	end
end

function GenerateTerrain()
	print("Globe: terrain");
	local cells = Cells();
	local tempNoise = Noise.Create("Globe temperature");
	local wetNoise = Noise.Create("Globe moisture");
	local T = {
		grass = GameInfoTypes.TERRAIN_GRASS, plains = GameInfoTypes.TERRAIN_PLAINS, desert = GameInfoTypes.TERRAIN_DESERT,
		tundra = GameInfoTypes.TERRAIN_TUNDRA, snow = GameInfoTypes.TERRAIN_SNOW,
		coast = GameInfoTypes.TERRAIN_COAST, ocean = GameInfoTypes.TERRAIN_OCEAN,
	};
	local W, H = Map.GetGridSize();
	for y = 0, H - 1 do
		for x = 0, W - 1 do
			if Map.IsVoidPlot(x, y) then
				Map.GetPlot(x, y):SetTerrainType(T.ocean, false, false);
			end
		end
	end
	for i, c in ipairs(cells) do
		local plot = c.plot;
		if plot:IsWater() then
			-- coast next to land, ocean elsewhere
			local coastal = false;
			for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
				local n = Map.PlotDirection(c.x, c.y, dir);
				if n and not n:IsWater() then coastal = true; break; end
			end
			plot:SetTerrainType(coastal and T.coast or T.ocean, false, false);
		else
			local cold = math.abs(c.lat) + (tempNoise:Fractal(c, 3, 3) - 0.5) * 24;
			local wet = wetNoise:Fractal(c, 2.5, 4);
			local t;
			if cold > 74 then t = T.snow;
			elseif cold > 60 then t = T.tundra;
			elseif cold > 14 and cold < 36 and wet < 0.42 then t = T.desert;
			elseif wet < 0.52 then t = T.plains;
			else t = T.grass; end
			plot:SetTerrainType(t, false, false);
		end
	end
end

-------------------------------------------------------------------------------
-- rivers and lakes. A vertex is three mutually adjacent cells; the edge x|y has two vertices, {x,y,z} and {x,y,w},
-- where z and w are the edge's two common neighbours. Rivers walk from vertex to vertex downhill, so the code needs
-- only neighbour lists and never the frames of the diamonds.
local g_nbr = nil;    -- plot index -> { neighbour plot index -> direction }
local g_elev = {};    -- plot index -> elevation
local function Neighbours()
	if g_nbr then return g_nbr; end
	g_nbr = {};
	for i, c in ipairs(Cells()) do
		local t = {};
		for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
			local n = Map.PlotDirection(c.x, c.y, dir);
			if n then t[n:GetPlotIndex()] = dir; end
		end
		g_nbr[c.plot:GetPlotIndex()] = t;
	end
	return g_nbr;
end

-- the edge's common neighbour other than z: the third cell of the edge's other vertex
local function OtherVertexCell(x, y, z)
	local nbr = Neighbours();
	for w, _ in pairs(nbr[x]) do
		if w ~= z and w ~= y and nbr[y][w] ~= nil then return w; end
	end
	return nil;
end

-- the next existing direction clockwise from dir around plot index x (a pentagon skips its missing side)
local function ClockwiseNeighbour(x, dir)
	local plot = Map.GetPlotByIndex(x);
	for k = 1, 5 do
		local n = Map.PlotDirection(plot:GetX(), plot:GetY(), (dir + k) % 6);
		if n then return n:GetPlotIndex(); end
	end
	return nil;
end

local function IsWaterIndex(i) return Map.GetPlotByIndex(i):IsWater(); end

-- a river on edge x|y, flowing from the vertex with third cell z to the one with third cell w
local function SetRiver(x, y, z, w)
	local dir = Neighbours()[x][y];
	local plot = Map.GetPlotByIndex(x);
	plot:SetGlobeRiverEdge(dir, true, ClockwiseNeighbour(x, dir) == w);
end

local function AddGlobeLakes()
	-- single-plot lakes in low inland land, about one per 120 land plots
	local cells = Cells();
	local nbr = Neighbours();
	local candidates = {};
	for i, c in ipairs(cells) do
		local plot = c.plot;
		if not plot:IsWater() and not plot:IsMountain() and not plot:IsHills() and math.abs(c.lat) < 70 then
			local inland = true;
			for n, _ in pairs(nbr[plot:GetPlotIndex()]) do
				local q = Map.GetPlotByIndex(n);
				if q:IsWater() then inland = false; break; end
				for m, _ in pairs(nbr[n]) do
					if Map.GetPlotByIndex(m):IsWater() then inland = false; break; end
				end
				if not inland then break; end
			end
			if inland then table.insert(candidates, plot); end
		end
	end
	local land = 0;
	for i, c in ipairs(cells) do if not c.plot:IsWater() then land = land + 1; end end
	local want = math.floor(land / 120);
	local made = 0;
	while made < want and #candidates > 0 do
		local k = Map.Rand(#candidates, "Globe lake") + 1;
		local plot = candidates[k];
		candidates[k] = candidates[#candidates];
		table.remove(candidates);
		local ok = true;
		for n, _ in pairs(nbr[plot:GetPlotIndex()]) do
			if IsWaterIndex(n) then ok = false; break; end
		end
		if ok then
			plot:SetPlotType(PlotTypes.PLOT_OCEAN, false, false);
			plot:SetTerrainType(GameInfoTypes.TERRAIN_COAST, false, false);
			made = made + 1;
		end
	end
	return made;
end

function AddRivers()
	local cells = Cells();
	local nbr = Neighbours();
	local lakes = AddGlobeLakes();
	for i, c in ipairs(cells) do
		local e = g_land[i] or 0;
		if c.plot:IsMountain() then e = e + 0.3; elseif c.plot:IsHills() then e = e + 0.12; end
		g_elev[c.plot:GetPlotIndex()] = e;
	end
	local function VertexElevation(a, b, c2) return g_elev[a] + g_elev[b] + g_elev[c2]; end
	local function TouchesWater(a, b, c2) return IsWaterIndex(a) or IsWaterIndex(b) or IsWaterIndex(c2); end

	-- sources: land vertices beside hills or mountains, highest first after a shuffle
	local sources = {};
	for i, c in ipairs(cells) do
		local a = c.plot:GetPlotIndex();
		if (c.plot:IsHills() or c.plot:IsMountain()) and math.abs(c.lat) < 72 then
			for b, _ in pairs(nbr[a]) do
				for c2, _ in pairs(nbr[a]) do
					if b < c2 and nbr[b][c2] ~= nil and not TouchesWater(a, b, c2) then
						table.insert(sources, { a, b, c2 });
					end
				end
			end
		end
	end
	local land = 0;
	for i, c in ipairs(cells) do if not c.plot:IsWater() then land = land + 1; end end
	local want = math.floor(land / 28);
	local used = {};     -- plot index -> true once a river touches it
	local rivers, edges, toWater = 0, 0, 0;
	local tries = 0;
	while rivers < want and #sources > 0 and tries < want * 20 do
		tries = tries + 1;
		local k = Map.Rand(#sources, "Globe river source") + 1;
		local v = sources[k];
		sources[k] = sources[#sources];
		table.remove(sources);
		if not (used[v[1]] or used[v[2]] or used[v[3]]) then
			-- walk: at vertex {x,y,z} having come along x|y (or from the source, along none), step along one of the
			-- other edges to the lowest next vertex
			local path = {};
			local seen = {};
			local cur = { v[1], v[2], v[3] };
			local from = nil;  -- the edge we came along, as a pair
			seen[table.concat({ math.min(v[1], v[2], v[3]), math.max(v[1], v[2], v[3]), v[1] + v[2] + v[3] }, ",")] = true;
			local reached = false;
			for step = 1, 40 do
				local best, bestE = nil, nil;
				for e = 1, 3 do
					local x, y, z = cur[e], cur[e % 3 + 1], cur[(e + 1) % 3 + 1];
					local isFrom = from and ((from[1] == x and from[2] == y) or (from[1] == y and from[2] == x));
					if not isFrom then
						local w = OtherVertexCell(x, y, z);
						if w then
							local key = table.concat({ math.min(x, y, w), math.max(x, y, w), x + y + w }, ",");
							if not seen[key] then
								local ev = VertexElevation(x, y, w) + Map.Rand(100, "Globe river meander") / 2000;
								if not bestE or ev < bestE then best, bestE = { x, y, z, w, key }, ev; end
							end
						end
					end
				end
				if not best then break; end
				table.insert(path, best);
				seen[best[5]] = true;
				from = { best[1], best[2] };
				cur = { best[1], best[2], best[4] };
				if TouchesWater(best[1], best[2], best[4]) or used[best[4]] then reached = true; break; end
			end
			if reached and #path >= 3 then
				for _, s in ipairs(path) do
					SetRiver(s[1], s[2], s[3], s[4]);
					used[s[1]] = true; used[s[2]] = true;
					edges = edges + 1;
				end
				rivers = rivers + 1;
				toWater = toWater + 1;
			end
		end
	end
	print(string.format("Globe: %d lakes, %d rivers with %d edges", lakes, rivers, edges));
end

function AddLakes()
	-- lakes are made in AddRivers, before the rivers, so rivers can end in them
end

function AddFeatures()
	print("Globe: features");
	local cells = Cells();
	local F = {
		ice = GameInfoTypes.FEATURE_ICE, forest = GameInfoTypes.FEATURE_FOREST,
		jungle = GameInfoTypes.FEATURE_JUNGLE, marsh = GameInfoTypes.FEATURE_MARSH,
		flood = GameInfoTypes.FEATURE_FLOOD_PLAINS,
	};
	local woodNoise = Noise.Create("Globe woods");
	for i, c in ipairs(cells) do
		local plot = c.plot;
		local alat = math.abs(c.lat);
		if plot:IsWater() then
			if alat > 76 and F.ice and plot:CanHaveFeature(F.ice) then
				plot:SetFeatureType(F.ice, -1);
			end
		elseif not plot:IsMountain() then
			local w = woodNoise:Fractal(c, 4, 3);
			if F.flood and plot:IsRiver() and not plot:IsHills() and plot:CanHaveFeature(F.flood) then
				plot:SetFeatureType(F.flood, -1);
			elseif alat < 18 and w > 0.55 and plot:CanHaveFeature(F.jungle) then
				plot:SetFeatureType(F.jungle, -1);
			elseif w > 0.6 and plot:CanHaveFeature(F.forest) then
				plot:SetFeatureType(F.forest, -1);
			elseif w < 0.2 and alat < 40 and plot:CanHaveFeature(F.marsh) then
				plot:SetFeatureType(F.marsh, -1);
			end
		end
	end
	-- the DLL's placer uses only the topology's helpers, so it works unchanged
	local before = Map.GetNumNaturalWonders and Map.GetNumNaturalWonders() or -1;
	Map.DoPlaceNaturalWonders();
	local nw = 0;
	for i, c in ipairs(cells) do if c.plot:IsNaturalWonder() then nw = nw + 1; end end
	print(string.format("Globe: natural wonder plots %d", nw));
end

-------------------------------------------------------------------------------
-- starts: farthest-point sampling over good land by true distance; majors first, then city-states
local function StartScore(plot)
	if plot:IsWater() or plot:IsMountain() or plot:IsImpassable() or plot:IsNaturalWonder() then return nil; end
	local t = plot:GetTerrainType();
	if t == GameInfoTypes.TERRAIN_SNOW or t == GameInfoTypes.TERRAIN_TUNDRA or t == GameInfoTypes.TERRAIN_DESERT then return nil; end
	local score = 0;
	local x, y = plot:GetX(), plot:GetY();
	for dir = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
		local n = Map.PlotDirection(x, y, dir);
		if n and not n:IsWater() and not n:IsMountain() then score = score + 1; end
	end
	if plot:IsCoastalLand() then score = score + 2; end
	if plot:IsFreshWater() then score = score + 2; end
	return score;
end

local function PlaceStarts(players, candidates, chosen, minDist)
	for _, pid in ipairs(players) do
		local best, bestKey = nil, -1;
		for _, cand in ipairs(candidates) do
			if not cand.used then
				local d = 1000;
				for _, q in ipairs(chosen) do
					local dq = Map.PlotDistance(cand.x, cand.y, q:GetX(), q:GetY());
					if dq < d then d = dq; end
				end
				if d >= minDist then
					local key = d * 16 + cand.score;
					if key > bestKey then best, bestKey = cand, key; end
				end
			end
		end
		if best then
			best.used = true;
			table.insert(chosen, best.plot);
			Players[pid]:SetStartingPlot(best.plot);
		else
			print("Globe: no start left for player " .. pid);
		end
	end
end

local function AddResources(chosen)
	-- each land or coast cell draws a class (bonus, luxury, strategic) and then a resource it can hold;
	-- about 1 cell in 4 gets one, a little more next to starts
	local cells = Cells();
	local byClass = { bonus = {}, luxury = {}, strategic = {} };
	for row in GameInfo.Resources() do
		if row.ResourceClassType ~= "RESOURCECLASS_ARTIFACTS" then
			if row.ResourceUsage == 1 then table.insert(byClass.strategic, row);
			elseif row.ResourceUsage == 2 then table.insert(byClass.luxury, row);
			else table.insert(byClass.bonus, row); end
		end
	end
	local placed = { bonus = 0, luxury = 0, strategic = 0 };
	for i, c in ipairs(cells) do
		local plot = c.plot;
		if plot:GetResourceType() == -1 and not plot:IsMountain() and plot:GetTerrainType() ~= GameInfoTypes.TERRAIN_OCEAN then
			local near = 99;
			for _, q in ipairs(chosen) do
				local d = Map.PlotDistance(c.x, c.y, q:GetX(), q:GetY());
				if d < near then near = d; end
			end
			local roll = Map.Rand(100, "Globe resource");
			local class = nil;
			local boost = (near > 0 and near <= 3) and 6 or 0;
			if roll < 14 + boost then class = "bonus";
			elseif roll < 20 + boost then class = "luxury";
			elseif roll < 25 + boost then class = "strategic"; end
			if class then
				local valid = {};
				for _, row in ipairs(byClass[class]) do
					if plot:CanHaveResource(row.ID, false) then table.insert(valid, row); end
				end
				if #valid > 0 then
					local row = valid[Map.Rand(#valid, "Globe resource type") + 1];
					local amount = 1;
					if class == "strategic" then amount = 2 + Map.Rand(4, "Globe strategic amount"); end
					plot:SetResourceType(row.ID, amount);
					placed[class] = placed[class] + 1;
				end
			end
		end
	end
	print(string.format("Globe: resources bonus %d luxury %d strategic %d", placed.bonus, placed.luxury, placed.strategic));
end

function StartPlotSystem()
	print("Globe: starts");
	local cells = Cells();
	-- majors start only on big landmasses (an area holding at least 6% of all land); city-states on any with 8 tiles
	local landTotal, areaSize = 0, {};
	for _, c in ipairs(cells) do
		if not c.plot:IsWater() then
			landTotal = landTotal + 1;
			local a = c.plot:GetArea();
			areaSize[a] = (areaSize[a] or 0) + 1;
		end
	end
	local candidates, minorCandidates = {}, {};
	for _, c in ipairs(cells) do
		local s = StartScore(c.plot);
		if s and s >= 3 then
			local size = areaSize[c.plot:GetArea()] or 0;
			local cand = { plot = c.plot, x = c.x, y = c.y, score = s };
			if size >= 0.06 * landTotal then table.insert(candidates, cand); end
			if size >= 8 then table.insert(minorCandidates, cand); end
		end
	end
	local majors, minors = {}, {};
	for pid = 0, GameDefines.MAX_MAJOR_CIVS - 1 do
		if Players[pid]:IsEverAlive() then table.insert(majors, pid); end
	end
	for pid = GameDefines.MAX_MAJOR_CIVS, GameDefines.MAX_CIV_PLAYERS - 1 do
		if Players[pid]:IsEverAlive() then table.insert(minors, pid); end
	end
	local chosen = {};
	PlaceStarts(majors, candidates, chosen, 0);
	for _, cand in ipairs(candidates) do
		if cand.used then
			for _, m in ipairs(minorCandidates) do
				if m.plot == cand.plot then m.used = true; end
			end
		end
	end
	PlaceStarts(minors, minorCandidates, chosen, 4);
	print(string.format("Globe: %d major and %d minor starts from %d candidates", #majors, #minors, #candidates));
	AddResources(chosen);
	Map.RecalculateAreas();
end

function AddGoodies()
end

function DetermineContinents()
end
