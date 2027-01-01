-- GlobeView.lua
-- On a globe the map is stored as a flat net with cuts. The cuts run through the middle of cells: half of such a cell lies
-- on the net, the other half is shown by stand-ins across the cut, plots in the gaps that take after it. The engine draws
-- its marks on the net, so here a mark on a cell goes on its stand-ins too, and a unit's movement range, which the engine
-- looks for on the net, gets the plots beyond a cut.

include("FLuaVector");

if not Map.IsGlobe then
	-- a game DLL without globes: the map is flat, whatever was chosen for it
	if (PreGame.GetGameOption("GAMEOPTION_GLOBE") or 0) > 0 then
		print("Globe for VP: the game DLL has no globes. The mod has to be installed by the VP launcher.");
		Events.LoadScreenClose.Add(function()  -- while the game loads nobody listens yet; UI.AddPopup shows nothing here
			Events.SerialEventGameMessagePopup({ Type = ButtonPopupTypes.BUTTONPOPUP_TEXT, Data1 = 800, Option1 = true, Text = Locale.ConvertTextKey("TXT_KEY_GLOBE_NO_DLL") });
		end);
	end
	return;
end
if not Map.IsGlobe() then return; end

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

-- What the game's debug library would be for; the 64-bit patch brings it, as players have that library switched off.
local Scripts = VP64Globe;

-- The engine clears all marks by writing over width x width places of its 32,768: on a map wider than 181 it writes on past
-- them, and the game crashes. There the marks are cleared style by style, which stays within them.
local function ClearAll(event)
	for _, style in ipairs({ "", "AMRBorder", "BoostedResourcePlot", "BuyFill", "BuyOutline", "CityLimits", "CityOverlap", "Culture",
		"EditorHexStyle1", "EditorHexStyle2", "EditorHexStyle3", "EnemyFill", "EnemyOutline", "FireRangeBorder", "GUHB",
		"GroupBorder", "InfluenceBorder", "MovementRangeBorder", "OverlapFill", "OverlapOutline", "OwnedFill", "OwnedOutline",
		"RPPCR", "RangedAttackPreview", "RoutePlannerCityConnection", "RoutePlannerExclude", "RoutePlannerInclude",
		"SampleFilledHex", "SampleHexModel", "SampleStaticTexture", "SquadsBoxSelect", "SquadsGroupMovement", "SquadsHomeBase",
		"SquadsHomeBaseInvalid", "SquadsHomeBasePlace", "SquadsHomeBaseRemove", "TempBorder", "TradeRoute", "VacantFill",
		"VacantOutline", "ValidFireTargetBorder", "WorkedFill", "WorkedOutline",
		"WorkerPlanAssigned", "WorkerPlanBlocked", "WorkerPlanBuilt", "WorkerPlanChanged", "WorkerPlanInProgress",
		"WorkerPlanLocked", "WorkerPlanNotYet", "WorkerPlanPriority", "WorkerPlanQueuedHigh", "WorkerPlanQueuedLow",
		"WorkerPlanRouteMain", "WorkerPlanRouteNoBuild", "WorkerPlanRoutePlan", "WorkerPlanRoutePriority", "WorkerPlanRouteShortcut",
		"WorkerPlanRouteStrategic", "WorkerPlanSelected" }) do
		Events.ClearHexHighlightStyle(style);
	end
end
local function TakeHighlights()
	if not Scripts then return; end
	for _, env in ipairs(Scripts.GetScripts()) do
		local events = env.Events;
		local event = type(events) == "table" and events.SerialEventHexHighlight;
		local meta = type(event) == "table" and Scripts.GetMetatable(event);
		if meta and meta.__call and not marked[meta] then
			marked[meta] = meta.__call;
			meta.__call = WithStandIns(meta.__call);
		end
		event = Map.GetGridSize() > 181 and type(events) == "table" and events.ClearHexHighlights;
		meta = type(event) == "table" and Scripts.GetMetatable(event);
		if meta and meta.__call and not marked[meta] then
			marked[meta] = meta.__call;
			meta.__call = ClearAll;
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
-- CameraView.lua lists the plots in view, for the yield icons and the worker planner. It takes the corners of the screen down
-- to the net and lists the plots between them: beside a cut the wrong ones, and too few towards the edges of the screen. So
-- here it gets the plots the camera sees on the globe, and a new list whenever the camera moves.
local LEFT, RIGHT, BOTTOM, TOP = -0.45, 0.45, -0.25, 0.275;  -- the edges of the screen as CameraView.lua has them
local x0, y0 = GridToWorld(0, 0);
local x1 = GridToWorld(1, 0);
local _, y1 = GridToWorld(0, 1);
-- On the way out to the whole globe thousands of tiles come into view, and no yield icon on them can be read: making them
-- all stops the game for a moment. Zoom 1 is as far as a flat map goes. The worker planner's colours do show from there.
local ICONS_UP_TO = 1.25;
local PLANNER = GameInfoTypes.INTERFACEMODE_WORKER_PLANNER;

local function PlotsInView(cam, plots)
	local _, zoom = Map.GetGlobeCamera();
	if zoom and zoom > ICONS_UP_TO and not (PLANNER and UI.GetInterfaceMode() == PLANNER) then return; end
	-- the point of the net in the middle of the screen
	local a, b, c, d = cam[1][1], cam[2][1], cam[1][2], cam[2][2];
	local det = a * d - b * c;
	if math.abs(det) < 0.0001 then return; end
	local x, y = (b * cam[4][2] - d * cam[4][1]) / det, (c * cam[4][1] - a * cam[4][2]) / det;
	for index in pairs(Map.GetGlobePlotsInView(cam, x, y, (x - x0) / (x1 - x0), (y - y0) / (y1 - y0), LEFT, RIGHT, BOTTOM, TOP) or {}) do
		plots[index] = true;
	end
end

local function TakeCameraView()
	for _, env in ipairs(Scripts.GetScripts()) do
		if env.CountViewportPlots then
			local timer = env.ContextPtr[env.CPK.Util.Timer.Symbol];
			for _, task in pairs(timer and timer.entries or {}) do
				local place = {};
				for i = 1, 60 do
					local name = Scripts.GetUpvalue(task.callback, i);
					if not name then break; end
					place[name] = i;
				end
				if place.update_3d_view and place.should_update then
					Scripts.SetUpvalue(task.callback, place.update_3d_view, PlotsInView);
					Scripts.SetUpvalue(task.callback, place.should_update, true);
					local function Update() Scripts.SetUpvalue(task.callback, place.should_update, true); end
					Events.CameraViewChanged.Add(Update);
					Events.InterfaceModeChanged.Add(Update);  -- the worker planner opens or closes
					return true;
				end
			end
		end
	end
	return false;
end

-- its timer starts some time after the scripts are loaded, later than LoadScreenClose
if Map.GetGlobePlotsInView and Scripts then
	local wait, tries = 0, 0;
	ContextPtr:SetUpdate(function(seconds)
		wait = wait + seconds;
		if wait < 0.5 then return; end
		wait, tries = 0, tries + 1;
		local taken = TakeCameraView();
		if not taken and tries < 240 then return; end
		ContextPtr:ClearUpdate();
		print(taken and "CameraView.lua goes by the globe" or "CameraView.lua not found: yield icons may be missing beside the cuts");
	end);
end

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

	local function Add(plot, attack)
		if sent[plot:GetPlotIndex()] then return; end
		sent[plot:GetPlotIndex()] = true;
		local hex = ToHexFromGrid(Vector2(plot:GetX(), plot:GetY()));
		Events.AddUnitMoveHexRangeHex(hex.x, hex.y, 0, attack, rangeUnit);
	end
	for _, index in ipairs(Map.GetGlobeUnitRange(rangeOwner, rangeUnit)) do
		local plot = Map.GetPlotByIndex(index);
		-- an enemy is among them only if the unit can attack it this turn; a city on a tile never seen is not told
		Add(plot, plot:IsVisibleEnemyUnit(rangeOwner) or plot:IsEnemyCity(unit) and plot:IsRevealed(player:GetTeam(), false));
	end
end);
