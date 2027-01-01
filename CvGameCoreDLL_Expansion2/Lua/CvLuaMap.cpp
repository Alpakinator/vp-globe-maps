/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */
//+++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
//!	 \file		CvLuaMap.cpp
//!  \brief     Private implementation to CvLuaMap.
//!
//!		This file includes the implementation for a Lua Map singleton.
//!
//+++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
#include "CvGameCoreDLLPCH.h"
#include "../CvGameCoreDLLPCH.h"
#include "CvLuaMap.h"

#include "../CvFractal.h"
#include "../CvMap.h"
#include "../CvGlobeTopology.h"
#include "../CvGameCoreUtils.h"

#pragma warning(disable:4800 ) //forcing value to bool 'true' or 'false'

#define Method(func) lua_pushcclosure(L, l##func, 0); lua_setfield(L, 1, #func)

//------------------------------------------------------------------------------
CvMap* CvLuaMap::GetStaticInstance() { return &GC.getMap(); }
//------------------------------------------------------------------------------
void CvLuaMap::CreateFunctable(lua_State* L)
{
	lua_createtable(L,0,40);
	
	Method(Areas);
	Method(FindBiggestArea);
	Method(FindBiggestLandmassID);
	Method(FindWater);
	Method(GetClimate);
	Method(GetFractalFlags);
	Method(GetGridSize);
	Method(SetGlobe);
	Method(GetPlannedGlobe);
	Method(BecomeGlobe);
	Method(IsGlobe);
	Method(GetGlobeSize);
	Method(IsVoidPlot);
	Method(GetGlobeCellPosition);
	Method(GetGlobeLatLon);
	Method(GetGlobeStandIns);
	Method(GetGlobeUnitRange);
	Method(GetGlobePlotsInView);
	Method(SetGlobeCamera);
	Method(GetGlobeCamera);
	Method(SetMinimapPanel);
	Method(GetMinimapPlot);
	Method(SpinMinimap);
	Method(GetNumPlots);
	Method(GetNumResources);
	Method(GetNumResourcesOnLand);
	Method(GetPlot);
	Method(GetPlotByIndex);
	Method(GetPlotXY);
	Method(GetArea);
	Method(GetIndexAfterLastArea);
	Method(GetLandPlots);
	Method(GetNumAreas);
	Method(GetNumLandAreas);
	Method(GetRandomResourceQuantity);
	Method(GetSeaLevel);
	Method(GetWorldSize);
	Method(IsPlot);
	Method(IsWrapX);
	Method(IsWrapY);
	Method(MaxPlotDistance);
	Method(Rand);
	Method(CalculateAreas);
	Method(RecalculateAreas);
	Method(PlotDistance);
	Method(PlotXYWithRangeCheck);
	Method(PlotDirection);
	Method(DefaultContinentStamper);
	Method(DoPlaceNaturalWonders);
	Method(GetCustomOption);
	Method(UpdateDeferredFog);
	Method(ChangeAIMapHint);
	Method(GetAIMapHint);
	Method(GetNumTilesOfLandmass);
}
//------------------------------------------------------------------------------
int CvLuaMap::lAreas(lua_State* L)
{
	lua_pushcclosure(L, CvLuaMap::lAreasAux, 0);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lAreasAux(lua_State* L)
{
	int it = 0;
	CvArea* pkArea = NULL;

	if(lua_isnoneornil(L, 2))
	{
		pkArea = GC.getMap().firstArea(&it);
	}
	else
	{
		it = lua_tointeger(L, 2);
		pkArea = GC.getMap().nextArea(&it);
	}

	if(pkArea)
	{
		lua_pushinteger(L, it);
		luaEx_pushArea(L, pkArea);
		return 2;
	}

	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lFindBiggestArea(lua_State* L)
{
	const bool bWater = lua_toboolean(L, 1);

	CvArea* pkArea = GC.getMap().findBiggestArea(bWater);
	luaEx_pushArea(L,pkArea);
	
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lFindBiggestLandmassID(lua_State* L)
{
	// There's no CvLuaLandmass, so the best we can do is return the ID
	const bool bWater = lua_toboolean(L, 1);

	CvLandmass* pkLandmass = GC.getMap().findBiggestLandmass(bWater);
	if(pkLandmass)
	{
		lua_pushinteger(L, pkLandmass->GetID());
		return 1;
	}

	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lFindWater(lua_State* L)
{
	CvPlot* pkPlot = luaEx_toPlot(L, 1);
	const int iRange = luaL_checkint(L, 2);
	const bool bFreshWater = lua_toboolean(L, 3);
	const bool bResult = GC.getMap().findWater(pkPlot, iRange, bFreshWater);

	lua_pushboolean(L, bResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetClimate(lua_State* L)
{
	lua_pushinteger(L, GC.getMap().getClimate());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetFractalFlags(lua_State* L)
{
	int flags = GC.getMap().getMapFractalFlags();
	lua_createtable(L, 0, 2);
	if((flags & CvFractal::FRAC_WRAP_X) != 0)
	{
		lua_pushboolean(L, TRUE);
		lua_setfield(L, -2, "FRAC_WRAP_X");
	}

	if((flags & CvFractal::FRAC_WRAP_Y) != 0)
	{
		lua_pushboolean(L, TRUE);
		lua_setfield(L, -2, "FRAC_WRAP_Y");
	}

	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetGridSize(lua_State* L)
{
	const int width  = GC.getMap().getGridWidth();
	const int height = GC.getMap().getGridHeight();

	lua_pushinteger(L, width);
	lua_pushinteger(L, height);
	return 2;
}

//------------------------------------------------------------------------------
int CvLuaMap::lGetNumPlots(lua_State* L)
{
	lua_pushinteger(L, GC.getMap().numPlots());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetNumResources(lua_State* L)
{
	const ResourceTypes eResource = (ResourceTypes)luaL_checkinteger(L, 1);

	const int iResult = GC.getMap().getNumResources(eResource);
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetNumResourcesOnLand(lua_State* L)
{
	const ResourceTypes eResource = (ResourceTypes)luaL_checkinteger(L, 1);

	const int iResult = GC.getMap().getNumResourcesOnLand(eResource);
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetPlot(lua_State* L)
{
	const int x = lua_tointeger(L, 1);
	const int y = lua_tointeger(L, 2);

	CvPlot* pPlot = GC.getMap().plot(x, y);
	luaEx_pushPlot(L,pPlot);
	
	return 1;
}

//------------------------------------------------------------------------------
int CvLuaMap::lGetPlotByIndex(lua_State* L)
{
	const int iIndex = lua_tointeger(L, 1);

	CvPlot* pPlot = GC.getMap().plotByIndex(iIndex);
	luaEx_pushPlot(L,pPlot);
	
	return 1;
}

//------------------------------------------------------------------------------
// The scripts find what lies within a range by going through all offsets up to it and measuring the distance of each plot, for
// rebasing out to 60. A globe's offsets name places only out to CHART_RADIUS. Farther out the offsets of length d stand for the
// cells at distance d, each for one, in no particular direction: there are never more such cells than offsets.
static CvPlot* farGlobePlot(const CvMap& kMap, int iX, int iY, int iDX, int iDY)
{
	const CvGlobeTopology* pGlobe = kMap.getGlobe();
	const int iCenter = kMap.plotCell(iX, iY);
	const int iDistance = CvGlobeTopology::hexLength(iDX, iDY);
	if (iCenter < 0)
		return NULL;

	// all cells by their distance from the last center: the same for all globes of a size
	static int s_iN = 0;
	static int s_iCenter = -1;
	static std::vector< std::vector<int> > s_vviRings;
	if (s_iN != pGlobe->getN() || s_iCenter != iCenter)
	{
		s_vviRings.clear();
		for (int iCell = 0; iCell < pGlobe->numCells(); iCell++)
		{
			const size_t uiRing = pGlobe->distance(iCenter, iCell);
			if (uiRing >= s_vviRings.size())
				s_vviRings.resize(uiRing + 1);
			s_vviRings[uiRing].push_back(iCell);
		}
		s_iN = pGlobe->getN();
		s_iCenter = iCenter;
	}
	if (iDistance >= (int)s_vviRings.size())
		return NULL;

	// the offset's place among the 6d of its length, side by side from (d, 0)
	int iPlace;
	if (iDX > 0 && iDY >= 0)
		iPlace = iDY;
	else if (iDY == iDistance && iDX > -iDistance)
		iPlace = iDistance - iDX;
	else if (iDX == -iDistance && iDY > 0)
		iPlace = 3 * iDistance - iDY;
	else if (iDX < 0 && iDY <= 0)
		iPlace = 3 * iDistance - iDY;
	else if (iDY == -iDistance && iDX < iDistance)
		iPlace = 4 * iDistance + iDX;
	else
		iPlace = 6 * iDistance + iDY;
	const std::vector<int>& viRing = s_vviRings[iDistance];
	return iPlace < (int)viRing.size() ? kMap.cellPlot(viRing[iPlace]) : NULL;
}
//------------------------------------------------------------------------------
// plot GetPlotXY([int x], [int y], int dx, int dy)
int CvLuaMap::lGetPlotXY(lua_State* L)
{
	int x, y;
	int dx, dy;
	const int count = lua_gettop(L);

	if(count == 2)
	{
		x = 0;
		y = 0;
		dx = lua_tointeger(L, 1);
		dy = lua_tointeger(L, 2);
	}
	else
	{
		x = lua_tointeger(L, 1);
		y = lua_tointeger(L, 2);
		dx = lua_tointeger(L, 3);
		dy = lua_tointeger(L, 4);
	}

	const CvMap& kMap = GC.getMap();
	const bool bFar = kMap.isGlobe() && CvGlobeTopology::hexLength(dx, dy) > CvGlobeTopology::CHART_RADIUS;
	CvPlot* pkPlot = bFar ? farGlobePlot(kMap, x, y, dx, dy) : plotXY(x, y, dx, dy);
	luaEx_pushPlot(L, pkPlot);
	return 1;
}

//------------------------------------------------------------------------------
int CvLuaMap::lGetArea(lua_State* L)
{
	const int iID = lua_tointeger(L, 1);

	CvArea* pArea = GC.getMap().getAreaById(iID);
	luaEx_pushArea(L, pArea);
	
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetIndexAfterLastArea(lua_State* L)
{
	const int iResult = GC.getMap().getIndexAfterLastArea();
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetLandPlots(lua_State* L)
{
	const int iResult = GC.getMap().getLandPlots();
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetNumAreas(lua_State* L)
{
	const int iResult = GC.getMap().getNumAreas();
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetNumLandAreas(lua_State* L)
{
	const int iResult = GC.getMap().getNumLandAreas();
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetRandomResourceQuantity(lua_State* L)
{
	const ResourceTypes eResource = (ResourceTypes)luaL_checkinteger(L, 1);

	const int iResult = GC.getMap().getRandomResourceQuantity(eResource);
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetSeaLevel(lua_State* L)
{
	lua_pushinteger(L, GC.getMap().getSeaLevel());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetWorldSize(lua_State* L)
{
	lua_pushinteger(L, GC.getMap().getWorldSize());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lIsPlot(lua_State* L)
{
	int x = lua_tointeger(L, 1);
	int y = lua_tointeger(L, 2);

	const bool bResult = GC.getMap().isPlot(x, y);

	lua_pushboolean(L, bResult);
	return 1;
}
//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
// Map.SetGlobe(N): a map script's GetMapInitData asks for a GP(N,0) globe; it must return Width 5N, Height 3N+7,
// WrapX true. Map.SetGlobe(0) cancels.
int CvLuaMap::lSetGlobe(lua_State* L)
{
	const int iN = luaL_checkint(L, 1);
	CvMap::SetPendingGlobe(iN >= CvGlobeTopology::MIN_N && iN <= CvGlobeTopology::MAX_N ? iN : 0);
	lua_pushboolean(L, iN == 0 || (iN >= CvGlobeTopology::MIN_N && iN <= CvGlobeTopology::MAX_N));
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lIsGlobe(lua_State* L)
{
	lua_pushboolean(L, GC.getMap().isGlobe());
	return 1;
}
//------------------------------------------------------------------------------
// Map.GetPlannedGlobe(): N of the globe this new map is to become (the Globe option), 0 for a flat map
int CvLuaMap::lGetPlannedGlobe(lua_State* L)
{
	lua_pushinteger(L, CvMap::GetPlannedGlobe());
	return 1;
}
//------------------------------------------------------------------------------
// Map.BecomeGlobe(N): the flat map a script has just made (Width 5N, Height 3N+7, WrapX) turns into a GP(N,0) globe:
// every cell takes the plot, terrain and feature at its longitude and latitude. Rivers are taken off. True when done.
int CvLuaMap::lBecomeGlobe(lua_State* L)
{
	const int iN = luaL_checkint(L, 1);
	lua_pushboolean(L, iN >= CvGlobeTopology::MIN_N && iN <= CvGlobeTopology::MAX_N && GC.getMap().becomeGlobe(iN));
	return 1;
}
//------------------------------------------------------------------------------
// The camera is the 64-bit patch's; its server offers one function for it. 0 in every other host.
static unsigned int GlobeCameraCall(int iWhat, unsigned int uiValue)
{
	typedef unsigned int (__cdecl* Fn)(int, unsigned int);
	static const Fn s_pfn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(NULL), "VP64GlobeCameraCall")));
	return s_pfn ? s_pfn(iWhat, uiValue) : 0;
}
// How many times as large as the globe the ball is that the ground lies on, for CvMap::globePlotsInView
static double GlobeBall(int iN, double fHeight)
{
	const unsigned int uiBall = GlobeCameraCall(2, (unsigned int)iN << 24 | (unsigned int)(fHeight > 0 ? std::min(fHeight * 16, 16777215.0) : 0));
	return uiBall > 0 ? uiBall / 10000.0 : 1.0;
}
//------------------------------------------------------------------------------
// Map.SetGlobeCamera(close, middle, far, flatter) -> close, middle, far, flatter: how steeply the camera looks down on a globe at the closest,
// the middle and the farthest zoom, in whole degrees; middle 0: halfway between the others. Without arguments: the suggested
// angles. flatter: how much flatter than the globe the ground lies close up, 0 (as the globe) to 100. Returns what is in
// force; nothing where the host has no such camera. For this player's view only.
int CvLuaMap::lSetGlobeCamera(lua_State* L)
{
	unsigned int uiAngles = 0;
	if (lua_gettop(L) > 0)
	{
		// a byte each; the server holds them to its limits
		const int iClose = range(luaL_checkint(L, 1), 1, 90), iMiddle = range(luaL_checkint(L, 2), 0, 90), iFar = range(luaL_checkint(L, 3), 1, 90);
		uiAngles = (unsigned int)(iClose | iMiddle << 8 | iFar << 16) | (unsigned int)range(luaL_optint(L, 4, 0), 0, 100) << 24;
	}
	uiAngles = GlobeCameraCall(0, uiAngles);
	if (uiAngles == 0)
		return 0;
	lua_pushinteger(L, uiAngles & 255);
	lua_pushinteger(L, uiAngles >> 8 & 255);
	lua_pushinteger(L, uiAngles >> 16 & 255);
	lua_pushinteger(L, uiAngles >> 24);
	return 4;
}
//------------------------------------------------------------------------------
// Map.GetGlobeCamera() -> the angle the camera has now, in degrees, and its zoom: 0 the closest, 1 the farthest, more on the
// way out to the whole globe. Nothing while no globe is shown.
int CvLuaMap::lGetGlobeCamera(lua_State* L)
{
	const unsigned int uiLook = GlobeCameraCall(1, 0);
	if (uiLook == 0)
		return 0;
	lua_pushnumber(L, (uiLook & 0xFFFF) / 100.0);
	lua_pushnumber(L, (uiLook >> 16) / 1000.0);
	return 2;
}
//------------------------------------------------------------------------------
// The minimap's picture is drawn in the 64-bit server, which offers one function for it. NULL in every other host.
static int MinimapCall(int iWhat, int iA, int iB, int iC)
{
	typedef int (__cdecl* Fn)(int, int, int, int);
	static const Fn s_pfn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(NULL), "VP64MinimapCall")));
	return s_pfn ? s_pfn(iWhat, iA, iB, iC) : (iWhat == 1 ? -1 : 0);
}
//------------------------------------------------------------------------------
// Map.SetMinimapPanel(look, width, height): how the minimap is drawn: 0 a flat map, 1 a globe, 2 the whole globe as one
// map; -1 the game's own panel. False when nothing here can draw it: the panel then stays as the game has it.
int CvLuaMap::lSetMinimapPanel(lua_State* L)
{
	lua_pushboolean(L, MinimapCall(0, luaL_checkint(L, 1), luaL_optint(L, 2, 0), luaL_optint(L, 3, 0)) == 1);
	return 1;
}
//------------------------------------------------------------------------------
// Map.GetMinimapPlot(x, y) -> the X and Y of the plot under a pixel of the minimap; nothing beside the map
int CvLuaMap::lGetMinimapPlot(lua_State* L)
{
	const int iPlot = MinimapCall(1, luaL_checkint(L, 1), luaL_checkint(L, 2), 0);
	const CvPlot* pPlot = iPlot >= 0 && iPlot < GC.getMap().numPlots() ? GC.getMap().plotByIndexUnchecked(iPlot) : NULL;
	if (!pPlot)
		return 0;
	lua_pushinteger(L, pPlot->getX());
	lua_pushinteger(L, pPlot->getY());
	return 2;
}
//------------------------------------------------------------------------------
// Map.SpinMinimap(dx, dy, held): the globe on the minimap is dragged by so many pixels
int CvLuaMap::lSpinMinimap(lua_State* L)
{
	MinimapCall(2, luaL_checkint(L, 1), luaL_checkint(L, 2), lua_toboolean(L, 3));
	return 0;
}
//------------------------------------------------------------------------------
// N of the globe, 0 on a flat map
int CvLuaMap::lGetGlobeSize(lua_State* L)
{
	const CvGlobeTopology* pGlobe = GC.getMap().getGlobe();
	lua_pushinteger(L, pGlobe ? pGlobe->getN() : 0);
	return 1;
}
//------------------------------------------------------------------------------
// Map.IsVoidPlot(x, y): a globe's storage plot that is no cell; always false on flat maps
int CvLuaMap::lIsVoidPlot(lua_State* L)
{
	lua_pushboolean(L, GC.getMap().isVoidPlot(luaL_checkint(L, 1), luaL_checkint(L, 2)));
	return 1;
}
//------------------------------------------------------------------------------
// Map.GetGlobeCellPosition(x, y) -> px, py, pz: the cell's unit vector; nothing for void plots and flat maps
int CvLuaMap::lGetGlobeCellPosition(lua_State* L)
{
	const CvMap& kMap = GC.getMap();
	if (!kMap.isGlobe())
		return 0;
	const int iCell = kMap.plotCell(luaL_checkint(L, 1), luaL_checkint(L, 2));
	if (iCell < 0)
		return 0;
	double x, y, z;
	kMap.getGlobe()->position(iCell, x, y, z);
	lua_pushnumber(L, x);
	lua_pushnumber(L, y);
	lua_pushnumber(L, z);
	return 3;
}
//------------------------------------------------------------------------------
// Map.GetGlobeLatLon(x, y) -> latitude (-90..90, north positive), longitude (-180..179), in whole degrees
int CvLuaMap::lGetGlobeLatLon(lua_State* L)
{
	const CvMap& kMap = GC.getMap();
	if (!kMap.isGlobe())
		return 0;
	const int iCell = kMap.plotCell(luaL_checkint(L, 1), luaL_checkint(L, 2));
	if (iCell < 0)
		return 0;
	lua_pushinteger(L, kMap.getGlobe()->latitude(iCell));
	lua_pushinteger(L, kMap.getGlobe()->longitude(iCell));
	return 2;
}
//------------------------------------------------------------------------------
// Map.GetGlobeStandIns(x, y) -> x1, y1, x2, y2...: the void plots that show this cell beside the cuts of the map. What is
// marked on the cell has to be marked on them too; nothing for cells away from the cuts and flat maps.
int CvLuaMap::lGetGlobeStandIns(lua_State* L)
{
	const CvMap& kMap = GC.getMap();
	const CvPlot* pPlot = kMap.isGlobe() ? kMap.plot(luaL_checkint(L, 1), luaL_checkint(L, 2)) : NULL;
	if (!pPlot)
		return 0;
	int iCount = 0;
	for (int iPlot = kMap.firstGhost(pPlot->GetPlotIndex()); iPlot >= 0; iPlot = kMap.nextGhost(iPlot))
	{
		const CvPlot* pShows = kMap.plotByIndexUnchecked(iPlot);
		lua_pushinteger(L, pShows->getX());
		lua_pushinteger(L, pShows->getY());
		iCount += 2;
	}
	return iCount;
}
//------------------------------------------------------------------------------
// Map.GetGlobeUnitRange(player, unit) -> { index, ... }: the plots the unit can still get to this turn
int CvLuaMap::lGetGlobeUnitRange(lua_State* L)
{
	const PlayerTypes ePlayer = (PlayerTypes)luaL_checkint(L, 1);
	const CvUnit* pUnit = ePlayer >= 0 && ePlayer < MAX_PLAYERS ? GET_PLAYER(ePlayer).getUnit(luaL_checkint(L, 2)) : NULL;
	lua_newtable(L);
	if (!pUnit || pUnit->movesLeft() <= 0)
		return 1;
	const ReachablePlots kPlots = pUnit->GetAllPlotsInReachThisTurn();
	int iCount = 0;
	for (ReachablePlots::const_iterator it = kPlots.begin(); it != kPlots.end(); ++it)
	{
		lua_pushinteger(L, it->iPlotIndex);
		lua_rawseti(L, -2, ++iCount);
	}
	return 1;
}
//------------------------------------------------------------------------------
// Map.GetGlobePlotsInView(camera, wx, wy, x, y, left, right, bottom, top) -> { [index] = true, ... }: the plots a camera sees
// on the globe. camera: the matrix of Events.CameraViewChanged; wx, wy: the point of the flat world it looks at, and x, y the
// same point in columns and rows of the grid; the edges as x / depth and y / depth. Nothing on flat maps.
int CvLuaMap::lGetGlobePlotsInView(lua_State* L)
{
	const CvMap& kMap = GC.getMap();
	if (!kMap.isGlobe())
		return 0;
	luaL_checktype(L, 1, LUA_TTABLE);
	CvMap::GlobeView kView;
	for (int iRow = 0; iRow < 4; iRow++)
	{
		lua_rawgeti(L, 1, iRow + 1);
		luaL_checktype(L, -1, LUA_TTABLE);
		for (int iColumn = 0; iColumn < 3; iColumn++)
		{
			lua_rawgeti(L, -1, iColumn + 1);
			kView.m[iRow][iColumn] = luaL_checknumber(L, -1);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	// from the flat world's middle to the point looked at
	const double fWX = luaL_checknumber(L, 2);
	const double fWY = luaL_checknumber(L, 3);
	for (int iColumn = 0; iColumn < 3; iColumn++)
		kView.m[3][iColumn] += fWX * kView.m[0][iColumn] + fWY * kView.m[1][iColumn];
	kView.fLeft = luaL_checknumber(L, 6);
	kView.fRight = luaL_checknumber(L, 7);
	kView.fBottom = luaL_checknumber(L, 8);
	kView.fTop = luaL_checknumber(L, 9);
	kView.pfnBall = GlobeBall;
	std::vector<int> viPlots;
	kMap.globePlotsInView(luaL_checknumber(L, 4), luaL_checknumber(L, 5), kView, viPlots);
	lua_createtable(L, 0, (int)viPlots.size());
	for (size_t i = 0; i < viPlots.size(); i++)
	{
		lua_pushboolean(L, true);
		lua_rawseti(L, -2, viPlots[i]);
	}
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lIsWrapX(lua_State* L)
{
	lua_pushboolean(L, GC.getMap().isWrapX());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lIsWrapY(lua_State* L)
{
	lua_pushboolean(L, GC.getMap().isWrapY());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lMaxPlotDistance(lua_State* L)
{
	int iResult = GC.getMap().maxPlotDistance();
	lua_pushinteger(L, iResult);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lRand(lua_State* L)
{
	const int max_num = luaL_checkinteger(L, 1);
	const char* strLog = luaL_checkstring(L, 2);
	const int rand_val = GC.getGame().getMapRandNum(max_num, strLog);

	lua_pushinteger(L, rand_val);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lCalculateAreas(lua_State* L)
{
	(void)L; // Suppress unused parameter warning
	GC.getMap().calculateAreas();
	return 0;
}//------------------------------------------------------------------------------
int CvLuaMap::lRecalculateAreas(lua_State* L)
{
	(void)L; // Suppress unused parameter warning
	GC.getMap().recalculateAreas();
	return 0;
}
//------------------------------------------------------------------------------
// On a globe a script may work out a place that is no cell, such as the corner of a region's rectangle. It is measured from
// the cell that is seen there.
static void toShownPlot(int& iX, int& iY)
{
	const CvMap& kMap = GC.getMap();
	if (!kMap.isVoidPlot(iX, iY))
		return;
	int iTurn;
	const int iCell = kMap.getGlobe()->shownCell(iX, iY, iTurn);
	if (iCell < 0)
		return;
	iX = kMap.getGlobe()->storageX(iCell);
	iY = kMap.getGlobe()->storageY(iCell);
}
int CvLuaMap::lPlotDistance(lua_State* L)
{
	int iX1 = lua_tointeger(L, 1);
	int iY1 = lua_tointeger(L, 2);
	int iX2 = lua_tointeger(L, 3);
	int iY2 = lua_tointeger(L, 4);

	toShownPlot(iX1, iY1);
	toShownPlot(iX2, iY2);
	int iRetVal = plotDistance(iX1, iY1, iX2, iY2);

	lua_pushinteger(L, iRetVal);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lPlotXYWithRangeCheck(lua_State* L)
{
	int iX = lua_tointeger(L, 1);
	int iY = lua_tointeger(L, 2);
	int iDeltaHexX = lua_tointeger(L, 3);
	int iDeltaHexY = lua_tointeger(L, 4);
	int iRange = lua_tointeger(L, 5);
	CvPlot* pkPlot = plotXYWithRangeCheck(iX, iY, iDeltaHexX, iDeltaHexY, iRange);
	luaEx_pushPlot(L, pkPlot);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lPlotDirection(lua_State* L)
{
	int iX = lua_tointeger(L, 1);
	int iY = lua_tointeger(L, 2);
	DirectionTypes eDirection = (DirectionTypes)abs(static_cast<int>(lua_tointeger(L, 3) % 6));

	if (iX == INVALID_PLOT_COORD || iY == INVALID_PLOT_COORD)
	{
		lua_pushnil(L);
		return 1;
	}

	//safety first
	int iMapX = coordRange(iX, GC.getMap().getGridWidth(), GC.getMap().isWrapX());
	int iMapY = coordRange(iY, GC.getMap().getGridHeight(), GC.getMap().isWrapY());

	CvPlot* pkPlot = plotDirection(iMapX, iMapY, eDirection);

	luaEx_pushPlot(L, pkPlot);
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lDefaultContinentStamper(lua_State* L)
{
	(void)L; // Suppress unused parameter warning
	GC.getMap().DefaultContinentStamper();
	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lDoPlaceNaturalWonders(lua_State* L)
{
	(void)L; // Suppress unused parameter warning
	GC.getMap().DoPlaceNaturalWonders();
	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetCustomOption(lua_State* L)
{
	const char* szOptionName = luaL_checkstring(L, 1);
	int i = 0;
	if(CvPreGame::GetMapOption(szOptionName, i))
	{
		lua_pushinteger(L, i);
		return 1;
	}

	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lUpdateDeferredFog(lua_State* L)
{
	(void)L; // Suppress unused parameter warning
	GC.getMap().updateDeferredFog();
	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lChangeAIMapHint(lua_State* L)
{
	int iHint = lua_tointeger(L, 1);
	GC.getMap().ChangeAIMapHint(iHint);
	return 0;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetAIMapHint(lua_State* L)
{
	lua_pushinteger(L, GC.getMap().GetAIMapHint());
	return 1;
}
//------------------------------------------------------------------------------
int CvLuaMap::lGetNumTilesOfLandmass(lua_State* L)
{
	int iLandmass = lua_tointeger(L, 1);
	// a place of a globe's grid without a tile has no landmass (-1)
	CvLandmass* pLandmass = GC.getMap().getLandmassById(iLandmass);
	lua_pushinteger(L, pLandmass ? pLandmass->getNumTiles() : 0);
	return 1;
}

LuaTypes_DefineStatic( CvMap, CvLuaMap );
