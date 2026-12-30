-- GlobeCamera.lua
-- A small panel for the camera on a globe: how steeply it looks down at the closest, the middle and the farthest zoom, and
-- how much flatter than the globe the ground lies close up. It
-- opens from the list of overviews at the top right, changes the camera at once and keeps the angles for the next games.

if not Map.IsGlobe or not Map.IsGlobe() or not Map.SetGlobeCamera then return; end

local LEAST, MOST = 40, 80;  -- the limits of the 64-bit patch (globe_angle.h)
local SAVE_AFTER = 0.5;      -- seconds without a change

local settings = Modding.OpenUserData("GlobeMaps", 1);
local angles;                -- close, middle (0: halfway between the others), far, flatter (0 to 100): as the patch took them
local unsaved = nil;         -- seconds since the last change

local function Round(x) return math.floor(x + 0.5); end

local function Set(close, middle, far, flatter)
	local now;
	if close then
		now = { Map.SetGlobeCamera(close, middle, far, flatter) };
	else
		now = { Map.SetGlobeCamera() };
	end
	if #now == 4 then angles = now; end
end

local function Load()
	local close, middle, far = settings.GetValue("CameraClose"), settings.GetValue("CameraMiddle"), settings.GetValue("CameraFar");
	if close and middle and far then
		Set(close, middle, far, settings.GetValue("GroundFlatter") or 0);
	else
		Set();
	end
end

local function Save()
	if not unsaved then return; end
	unsaved = nil;
	settings.SetValue("CameraClose", angles[1]);
	settings.SetValue("CameraMiddle", angles[2]);
	settings.SetValue("CameraFar", angles[3]);
	settings.SetValue("GroundFlatter", angles[4]);
end

Load();
if not angles then return; end  -- the game's own renderer: no such camera

-------------------------------------------------------------------------------
local rows = {
	{ slider = Controls.CloseSlider, value = Controls.CloseValue, less = Controls.CloseLess, more = Controls.CloseMore },
	{ slider = Controls.MiddleSlider, value = Controls.MiddleValue, less = Controls.MiddleLess, more = Controls.MiddleMore },
	{ slider = Controls.FarSlider, value = Controls.FarValue, less = Controls.FarLess, more = Controls.FarMore },
};

local function Halfway() return (angles[1] + angles[3]) / 2; end
local function AngleOf(i) return i == 2 and angles[2] == 0 and Halfway() or angles[i]; end

-- held: the row whose slider the mouse moves; that one is not set
local function Show(held)
	for i, row in ipairs(rows) do
		local angle = AngleOf(i);
		row.value:LocalizeAndSetText(i == 2 and angles[2] == 0 and "TXT_KEY_GLOBE_CAMERA_ANGLE_HALFWAY" or "TXT_KEY_GLOBE_CAMERA_ANGLE", angle);
		if i ~= held then row.slider:SetValue((angle - LEAST) / (MOST - LEAST)); end
		row.less:SetDisabled(angle <= LEAST);
		row.more:SetDisabled(angle >= MOST);
	end
	Controls.HalfwayButton:SetDisabled(angles[2] == 0);
	Controls.FlatterValue:LocalizeAndSetText(angles[4] == 0 and "TXT_KEY_GLOBE_CAMERA_ROUND" or "TXT_KEY_GLOBE_CAMERA_FLATTER_BY", angles[4]);
	if held ~= 4 then Controls.FlatterSlider:SetValue(angles[4] / 100); end
	Controls.FlatterLess:SetDisabled(angles[4] <= 0);
	Controls.FlatterMore:SetDisabled(angles[4] >= 100);
end

local function Change(i, angle, held)
	angle = math.max(LEAST, math.min(MOST, angle));
	if angle == angles[i] then return; end
	local new = { angles[1], angles[2], angles[3] };
	new[i] = angle;
	Set(new[1], new[2], new[3], angles[4]);
	unsaved = 0;
	Show(held);
end

for i, row in ipairs(rows) do
	row.slider:RegisterSliderCallback(function(value) Change(i, LEAST + Round(value * (MOST - LEAST)), i); end);
	-- from a half, the next whole degree
	row.less:RegisterCallback(Mouse.eLClick, function() Change(i, math.ceil(AngleOf(i)) - 1); end);
	row.more:RegisterCallback(Mouse.eLClick, function() Change(i, math.floor(AngleOf(i)) + 1); end);
end

local function Flatten(flatter, held)
	flatter = math.max(0, math.min(100, flatter));
	if flatter == angles[4] then return; end
	Set(angles[1], angles[2], angles[3], flatter);
	unsaved = 0;
	Show(held);
end
Controls.FlatterSlider:RegisterSliderCallback(function(value) Flatten(Round(value * 20) * 5, 4); end);
Controls.FlatterLess:RegisterCallback(Mouse.eLClick, function() Flatten(angles[4] - 5); end);
Controls.FlatterMore:RegisterCallback(Mouse.eLClick, function() Flatten(angles[4] + 5); end);

Controls.HalfwayButton:RegisterCallback(Mouse.eLClick, function()
	Set(angles[1], 0, angles[3], angles[4]);
	unsaved = 0;
	Show();
end);

Controls.ResetButton:RegisterCallback(Mouse.eLClick, function()
	Set();
	unsaved = 0;
	Show();
end);

-------------------------------------------------------------------------------
local shownAngle, shownZoom;
local function OnUpdate(seconds)
	local angle, zoom = Map.GetGlobeCamera();
	if angle then
		angle, zoom = Round(angle * 10) / 10, Round(zoom * 100);
		if angle ~= shownAngle or zoom ~= shownZoom then
			shownAngle, shownZoom = angle, zoom;
			Controls.Now:LocalizeAndSetText(zoom > 100 and "TXT_KEY_GLOBE_CAMERA_NOW_BEYOND" or "TXT_KEY_GLOBE_CAMERA_NOW", angle, zoom);
		end
	end
	if unsaved then
		unsaved = unsaved + seconds;
		if unsaved >= SAVE_AFTER then Save(); end
	end
end

local function Close()
	Save();
	ContextPtr:ClearUpdate();
	Controls.Panel:SetHide(true);
end

local function Open()
	if not Controls.Panel:IsHidden() then return Close(); end
	Show();
	Controls.Panel:SetHide(false);
	ContextPtr:SetUpdate(OnUpdate);
end

Controls.CloseButton:RegisterCallback(Mouse.eLClick, Close);

LuaEvents.AdditionalInformationDropdownGatherEntries.Add(function(entries)
	-- art: the round button EUI makes of an entry
	table.insert(entries, { text = Locale.ConvertTextKey("TXT_KEY_GLOBE_CAMERA_TITLE"), call = Open, art = "DC45_GlobeCamera.dds" });
end);
LuaEvents.RequestRefreshAdditionalInformationDropdownEntries();

ContextPtr:SetShutdown(Save);
