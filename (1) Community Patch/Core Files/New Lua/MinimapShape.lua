-- MinimapShape.lua
-- Gives the minimap panel the shape of the map: a small globe on a globe, or the whole globe as one map, and a flat map's own
-- proportions, always on the same area of the screen. The pictures are drawn by the 64-bit patch (Map.SetMinimapPanel);
-- without it the panel stays as it is. Works on the panel of the game and on the one of EUI, whose files stay as they are.

if not Map.SetMinimapPanel then return; end

local WORLD_VIEW = "/InGame/WorldView/";
local OPTIONS_MENU = "/InGame/GameMenu/OptionsMenu_InGame/";
local STOCK_WIDTH, STOCK_HEIGHT = 320, 190;  -- the picture of the game's own panel
local SCALE = 0.8;                           -- of its sides
local AREA = STOCK_WIDTH * STOCK_HEIGHT * SCALE * SCALE;
local TURN_BUTTON_MIN = 0;                   -- narrower than the picture it never gets
local TURN_TEXT_MARGIN = 24;                 -- left and right of its text together
local TURN_FONTS = { "TwCenMT24", "TwCenMT22", "TwCenMT20", "TwCenMT18", "TwCenMT16" };
local FLAT, GLOBE, WORLD = 0, 1, 2;
local DRAG_FROM = 4;                         -- pixels: less is a click

local settings = Modding.OpenUserData("GlobeMaps", 1);
local isGlobe = Map.IsGlobe ~= nil and Map.IsGlobe();
local look = isGlobe and (settings.GetValue("WholeWorldMinimap") == 1 and WORLD or GLOBE) or FLAT;

local function Round(x) return math.floor(x + 0.5); end

-------------------------------------------------------------------------------
-- the size of the picture
local function PictureSize()
	local aspect;
	if look == GLOBE then
		-- a square whose globe covers as much as the game's rectangle
		local side = Round(math.sqrt(AREA * 4 / math.pi));
		return side, side;
	elseif look == WORLD then
		aspect = 2.055;
	else
		local columns, rows = Map.GetGridSize();
		aspect = (64 * columns) / (55.4256 * (rows - 1) + 36.95);
		aspect = math.max(0.5, math.min(3.2, aspect));
	end
	local width = Round(math.sqrt(AREA * aspect));
	return width, Round(AREA / width);
end

-------------------------------------------------------------------------------
-- The controls directly in a control, also those without an ID: sorting shows them to the comparison.
local function Children(control)
	local seen, list = {}, {};
	local function See(child)
		local name = tostring(child);
		if not seen[name] then
			seen[name] = true;
			list[#list + 1] = child;
		end
	end
	control:SortChildren(function(a, b)
		See(a);
		See(b);
		return false;
	end);
	return list;
end

-- the control inside root that holds the given one
local function ParentOf(control, root)
	if not control or not root or root:GetNumChildren() == 0 then return nil; end
	-- one alone is not sorted: it gets company
	if root:GetNumChildren() == 1 then Controls.Second:ChangeParent(root); end
	local children = Children(root);
	Controls.Second:ChangeParent(ContextPtr);
	for _, child in ipairs(children) do
		if tostring(child) == tostring(control) then return root; end
	end
	for _, child in ipairs(children) do
		local parent = ParentOf(control, child);
		if parent then return parent; end
	end
end

-------------------------------------------------------------------------------
local function Start(minimap)
	-- What stands around the picture keeps its distance to it: its places at 320 x 190.
	local function Remember(control)
		return control and { control = control, width = control:GetSizeX(), height = control:GetSizeY(), x = control:GetOffsetX(), y = control:GetOffsetY() };
	end
	local function Named(name) return ContextPtr:LookUpControl(WORLD_VIEW .. name); end

	local frame = Remember(Named("MiniMapPanel/MiniMapGrid"));  -- the game's panel
	local frameEUI = Named("MiniMapPanel/MinimapPanel");
	local stackEUI = Named("MiniMapPanel/OuterStack");
	local cornerImage = Named("MiniMapPanel/MiniMapImage");
	-- the column of round buttons on the left: Community Patch's panel has no name for it
	local buttons = ParentOf(Named("MiniMapPanel/StrategicViewButton"), ContextPtr:LookUpControl(WORLD_VIEW .. "MiniMapPanel"));
	local beside, above, onTurnButton = {}, {}, {};
	if frame then
		beside[1] = Remember(Named("MiniMapPanel/ImageBottom"));
		beside[#beside + 1] = Remember(Named("MiniMapPanel/SideStack"));
		beside[#beside + 1] = Remember(buttons);
	end
	local turnButton = Named("ActionInfoPanel/EndTurnButton");
	above[1] = Remember(turnButton);
	above[2] = Remember(Named("ActionInfoPanel/NotificationPanel/OuterStack"));
	-- The game's box about the tile under the mouse starts at the panel's left edge. Beside a panel narrower than the game's
	-- less of it fits before the notifications: a wider one starts farther left.
	local tileInfo = Remember(Named("PlotHelpText/TextBox"));
	local tileInfoLeft;
	local function PlaceTileInfo()
		if not tileInfo then return; end
		local notifications = above[2] and above[2].control:GetSizeX() or 0;
		tileInfo.control:SetOffsetX(math.min(tileInfoLeft, -notifications - tileInfo.control:GetSizeX()));
	end
	-- comes after the box's own listener, which sets the text
	if tileInfo then Events.SerialEventMouseOverHex.Add(PlaceTileInfo); end

	-- all that spans the turn button
	local function Spanning(control)
		if control:GetSizeX() >= 300 then onTurnButton[#onTurnButton + 1] = Remember(control); end
		if control:GetNumChildren() == 1 then Controls.Second:ChangeParent(control); end  -- one alone is not sorted
		if control:GetNumChildren() > 1 then
			for _, child in ipairs(Children(control)) do Spanning(child); end
		end
	end
	if turnButton then
		Spanning(turnButton);
		Controls.Second:ChangeParent(ContextPtr);
	end

	-- a text too long for the turn button is written smaller, and the longest on two lines
	local turnText = Named("ActionInfoPanel/EndTurnText");
	local function FitTurnText()
		if not turnText then return; end
		local room = turnButton:GetSizeX() - TURN_TEXT_MARGIN;
		turnText:SetWrapWidth(1000);
		local fits = false;
		for _, font in ipairs(TURN_FONTS) do
			turnText:SetFontByName(font);
			fits = turnText:GetSizeX() <= room;
			if fits then break; end
		end
		if not fits then
			turnText:SetFontByName("TwCenMT14");
			turnText:SetWrapWidth(room);
		end
		turnText:ReprocessAnchoring();
	end
	-- these come after the panel's own listeners, which set the text
	Events.SerialEventEndTurnDirty.Add(FitTurnText);
	Events.RemotePlayerTurnEnd.Add(FitTurnText);
	Events.ActivePlayerTurnEnd.Add(FitTurnText);

	local function Layout(width, height)
		local dx, dy = width - STOCK_WIDTH, height - STOCK_HEIGHT;
		minimap:SetSizeVal(width, height);
		if frame then
			frame.control:SetSizeVal(frame.width + dx, frame.height + dy);
			frame.control:ReprocessAnchoring();
			if cornerImage then cornerImage:ReprocessAnchoring(); end
			minimap:SetOffsetVal(dx / 2, dy / 2);  -- it hangs by its middle in a box of 320 x 190
		elseif frameEUI then
			frameEUI:SetSizeVal(width + 35, height + 87);
			frameEUI:ReprocessAnchoring();
		end
		minimap:ReprocessAnchoring();
		for _, place in ipairs(beside) do place.control:SetOffsetVal(place.x + dx, place.y); end
		for _, place in pairs(above) do place.control:SetOffsetVal(place.x, place.y + dy); end
		if tileInfo then
			tileInfoLeft = tileInfo.x - dx;
			tileInfo.control:SetOffsetY(tileInfo.y + dy);
			PlaceTileInfo();
		end
		local narrower = math.max(width, TURN_BUTTON_MIN) - STOCK_WIDTH;
		for _, place in ipairs(onTurnButton) do
			place.control:SetSizeVal(place.width + narrower, place.height);
			place.control:ReprocessAnchoring();
		end
		FitTurnText();
		if stackEUI then
			stackEUI:CalculateSize();
			stackEUI:ReprocessAnchoring();
		end
		Controls.Picture:SetSizeVal(width, height);
		Controls.Picture:SetTextureSizeVal(STOCK_WIDTH, STOCK_HEIGHT);  -- the whole picture, whatever its size
		Controls.Picture:ReprocessAnchoring();
	end

	local on = false;
	local function Apply()
		local width, height = PictureSize();
		on = Map.SetMinimapPanel(look, width, height);
		if not on then width, height = STOCK_WIDTH, STOCK_HEIGHT; end
		Layout(width, height);
		Controls.Picture:SetHide(not on);
		Controls.SwitchView:SetHide(not (on and isGlobe));
		if buttons then
			buttons:CalculateSize();
			buttons:ReprocessAnchoring();
		end
		Controls.SwitchView:LocalizeAndSetToolTip(look == WORLD and "TXT_KEY_MINIMAP_SHOW_GLOBE_TT" or "TXT_KEY_MINIMAP_SHOW_WORLD_TT");
	end

	-- comes after the panel's own listener, which sets the game's size
	Events.MinimapTextureBroadcastEvent.Add(function(handle)
		Controls.Picture:SetTextureHandle(handle);
		Apply();
	end);

	Controls.Picture:ChangeParent(minimap);
	if buttons then Controls.SwitchView:ChangeParent(buttons); end
	Controls.SwitchView:RegisterCallback(Mouse.eLClick, function()
		look = look == WORLD and GLOBE or WORLD;
		Apply();
	end);

	-- a click takes the camera there
	local dragged = false;
	minimap:RegisterCallback(Mouse.eLClick, function(_, _, _, x, y)
		if dragged then
			dragged = false;
		elseif not on then
			Events.MinimapClickedEvent(x, y);
		else
			local plotX, plotY = Map.GetMinimapPlot(x, y);
			local plot = plotX and Map.GetPlot(plotX, plotY);
			if plot then UI.LookAt(plot, 0); end
		end
	end);

	-- The 64-bit patch may take the minimap over only now, and on a flat map its option can be switched at any time: a click
	-- has to go by the picture that is there. (Asking ends a drag, so a globe, which keeps the option on, asks no more then.)
	local waited = 0;
	local function Watch(seconds)
		waited = on and isGlobe and 0 or waited + seconds;
		if waited > 0.5 then
			waited = 0;
			if Map.SetMinimapPanel(look, PictureSize()) ~= on then
				Apply();
				UI:RequestMinimapBroadcast();
			end
		end
	end

	if not isGlobe then
		ContextPtr:SetUpdate(Watch);
	else
		-- dragging turns the globe under the mouse
		local lastX, lastY;
		ContextPtr:SetUpdate(function(seconds)
			Watch(seconds);
			if not on or not minimap:IsTrackingLeftMouseButton() then
				if lastX then Map.SpinMinimap(0, 0, false); end
				lastX = nil;
				return;
			end
			local x, y = UIManager:GetMousePos();
			if not lastX then
				lastX, lastY, dragged = x, y, false;
			elseif dragged or math.abs(x - lastX) >= DRAG_FROM or math.abs(y - lastY) >= DRAG_FROM then
				dragged = true;
				if x ~= lastX or y ~= lastY then Map.SpinMinimap(x - lastX, y - lastY, true); end
				lastX, lastY = x, y;
			end
		end);

		-- the option goes in the options menu, under the one about tile recommendations
		local neighbour = ContextPtr:LookUpControl(OPTIONS_MENU .. "NoTileRecommendationsCheckbox");
		local stack = ParentOf(neighbour, ContextPtr:LookUpControl(OPTIONS_MENU .. "GamePanel"));
		if stack then
			Controls.WholeWorldOption:ChangeParent(stack);
			Controls.WholeWorldOption:SetHide(false);
			stack:CalculateSize();
			stack:ReprocessAnchoring();
		end
		Controls.WholeWorldOption:SetCheck(look == WORLD);
		Controls.WholeWorldOption:RegisterCheckHandler(function(checked)
			settings.SetValue("WholeWorldMinimap", checked and 1 or 0);
			look = checked and WORLD or GLOBE;
			Apply();
		end);
	end

	Apply();
	UI:RequestMinimapBroadcast();
end

-- the panel is made after the add-ins
local started = false;
Events.LoadScreenClose.Add(function()
	local minimap = ContextPtr:LookUpControl(WORLD_VIEW .. "MiniMapPanel/Minimap");
	if minimap and not started then
		started = true;
		Start(minimap);
	end
end);

ContextPtr:SetShutdown(function() Map.SetMinimapPanel(-1); end);
