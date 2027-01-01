/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */
#pragma once

#ifndef CIV5_MAP_H
#define CIV5_MAP_H

//
//	FILE:	 CvMap.h
//	AUTHOR:  Soren Johnson
//  MODDED:  The Civ 5 team
//	PURPOSE: Game map class
//-----------------------------------------------------------------------------
//	Copyright (c) 2010 Firaxis Games, Inc. All rights reserved.
//-----------------------------------------------------------------------------
//


#include "CvArea.h"
#include "CvPlot.h"
#include "CvInfos.h"
#include "CvPlotManager.h"
#include "CvGameCoreUtils.h"
#include "CvEnumMap.h"

class CvGlobeTopology;
namespace GlobeNet { struct Vec; }

//////////////////////////////////////////////////////////////////////////
// CvLandmass is a contiguous set of land (or water) plots
// CvLandmass can have multiple CvAreas which are separated by isthmuses or mountain ranges
//////////////////////////////////////////////////////////////////////////
class CvLandmass
{
public:
	CvLandmass();
	virtual ~CvLandmass();

	void init(int iID, bool bLand);
	int GetID() const;
	void SetID(int iID);

	int getNumTiles() const;
	void changeNumTiles(int iChange);

	bool isWater() const;
	bool isLake() const;

	char GetContinentType() const;
	void SetContinentType(const char cContinent);

	void ChangeCentroidX(int iChange);
	void ChangeCentroidY(int iChange);
	int GetCentroidX();
	int GetCentroidY();

	bool addArea(int iAreaID);

	//can only change this indirectly via associated areas
	int getUnitsPerPlayer(PlayerTypes eIndex) const;
	int getEnemyUnits(PlayerTypes eIndex) const;
	int getCitiesPerPlayer(PlayerTypes eIndex) const;
	int getPopulationPerPlayer(PlayerTypes eIndex) const;
	int getNumRevealedTiles(TeamTypes eTeam) const;
	int getNumUnrevealedTiles(TeamTypes eTeam) const;
	int getNumUnits() const;
	int getNumCities() const;
	int getTotalPopulation() const;
	int getNumResources(ResourceTypes eResource) const;

	// for serialization
	template<typename Landmass, typename Visitor>
	static void Serialize(Landmass& landmass, Visitor& visitor);
	virtual void read(FDataStream& kStream);
	virtual void write(FDataStream& kStream) const;

protected:

	int m_iID;
	int m_iNumTiles;
	char m_cContinentType;
	bool m_bWater;
	int m_iCentroidX;
	int m_iCentroidY;
	vector<int> m_vAreas;
};

FDataStream& operator<<(FDataStream&, const CvLandmass&);
FDataStream& operator>>(FDataStream&, CvLandmass&);


//////////////////////////////////////////////////////////////////////////
// An element of CvContinent is a contiguous set of land plots (including lakes and coasts), or of deep ocean plots
//////////////////////////////////////////////////////////////////////////
class CvContinent
{
public:
	CvContinent();
	virtual ~CvContinent();

	void init(int iID, bool bWater);
	int GetID() const;
	void SetID(int iID);

	int getNumTiles() const;
	void changeNumTiles(int iChange);

	bool isLand() const;

	void ChangeCentroidX(int iChange);
	void ChangeCentroidY(int iChange);
	int GetCentroidX();
	int GetCentroidY();

	// for serialization
	template<typename Continent, typename Visitor>
	static void Serialize(Continent& continent, Visitor& visitor);
	virtual void read(FDataStream& kStream);
	virtual void write(FDataStream& kStream) const;

protected:

	int m_iID;
	int m_iNumTiles;
	bool m_bLand;
	int m_iCentroidX;
	int m_iCentroidY;
};

FDataStream& operator<<(FDataStream&, const CvContinent&);
FDataStream& operator>>(FDataStream&, CvContinent&);


class CvRiver
{
public:
	CvRiver();
	virtual ~CvRiver();

	void init(int iID);
	int GetID() const;
	void SetID(int iID);

	void AddPlot(CvPlot* pPlot);
#if !defined(VP64_SPEED_SMALLHEAP)
#line 147
	vector<CvPlot*> GetPlots() const;
#else
	const vector<CvPlot*>& GetPlots() const; // VP64 (ticket 5181): no copy per call
#endif
#line 148

	// for serialization
	template<typename River, typename Visitor>
	static void Serialize(River& landmass, Visitor& visitor);
	virtual void read(FDataStream& kStream);
	virtual void write(FDataStream& kStream) const;

protected:

	int m_iID;
	vector<CvPlot*> m_vPlots;
};

FDataStream& operator<<(FDataStream&, const CvRiver&);
FDataStream& operator>>(FDataStream&, CvRiver&);

inline int coordRange(int iCoord, int iRange, bool bWrap)
{
	if(bWrap)
	{
		if(iCoord < 0)
		{
			return (iRange + (iCoord % iRange));
		}
		else if(iCoord >= iRange)
		{
			return (iCoord % iRange);
		}
	}

	return iCoord;
}

class CvPlotManager;
typedef std::set<CvPlot*, PrSortByPlotIndex> DeferredFogPlots;
typedef std::map<PlayerTypes, std::map<int, int>> UnitKillCount;

//
// CvMap
//
class CvMap
{
public:

	CvMap();
	virtual ~CvMap();

	void init(CvMapInitData* pInitInfo = NULL);
	void setupGraphical();
	void reset(CvMapInitData* pInitInfo);
	void uninit();

protected:
	void setup();
	void InitPlots();

public:

	void erasePlots();
	void setRevealedPlots(TeamTypes eTeam, bool bNewValue, bool bTerrainOnly = false);
	void setAllPlotTypes(PlotTypes ePlotType);

	void doTurn();

	void updateFog();
	void updateDeferredFog();
	void updateVisibility();
	void updateLayout(bool bDebug);
	void updateSight(bool bIncrement);
	void updateCenterUnit();
	void updateOwningCityForPlots(CvPlot* pPlot = 0, int iRange = 0);
	void updateYield();
	void updateAdjacency();
	bool initGlobe(int iN);
	// a finished flat map on a globe's grid turns into that globe; for map scripts, before starts and resources
	bool becomeGlobe(int iN);
	// the Globe option: sets the grid of the globe a new map will become; false when it stays flat
	static bool PlanGlobe(CvMapInitData& kData);
	static int GetPlannedGlobe();
	void EndGlobePlan();	// the map is made: the plan is this process's own, a player who loads the game does not have it
	void initGlobeGhosts();
	// Globe maps: the camera may go out until the whole globe is in view. From the start with its game option, else for
	// everyone once somebody has been around the globe, or knows the technology that shows the map. Sends it to the renderer.
	bool IsGlobeFarView() const { return m_bGlobeFarView; }
	void UpdateGlobeFarView();
	// Has the team seen its way around the globe: every longitude outside the polar regions, or so much, in a ring or in
	// one piece, that the unseen rest falls apart into parts of at most 60% of the globe?
	bool IsAroundGlobe(TeamTypes eTeam) const;

	void verifyUnitValidPlot(PlayerTypes eForSpecificPlayer = NO_PLAYER);
	void verifyUnitValidPlot(vector<TeamTypes>& vAffectedTeams);

	CvPlot* syncRandPlot(int iFlags = 0, int iArea = -1, int iMinUnitDistance = -1, int iTimeout = 100);

	CvCity* findCity(int iX, int iY, PlayerTypes eOwner = NO_PLAYER, TeamTypes eTeam = NO_TEAM, bool bSameArea = true, bool bCoastalOnly = false, TeamTypes eTeamAtWarWith = NO_TEAM, DirectionTypes eDirection = NO_DIRECTION, const CvCity* pSkipCity = NULL);
	CvUnit* findUnit(int iX, int iY, PlayerTypes eOwner = NO_PLAYER, bool bReadyToSelect = false, bool bWorkers = false);
	CvPlot* findNearestStartPlot(int iX, int iY, PlayerTypes& eOwner);

	CvArea* findBiggestArea(bool bWater);
	CvLandmass* findBiggestLandmass(bool bWater);

	int getMapFractalFlags();
	bool findWater(CvPlot* pPlot, int iRange, bool bFreshWater);

	inline int isPlot(int iX, int iY) const
	{
		return ((iX >= 0) && (iX < getGridWidth()) && (iY >= 0) && (iY < getGridHeight()));
	}

	inline int numPlots() const
	{
		return m_iGridSize;
	}

	// how many tiles the world has: fewer than numPlots() on a globe, whose storage grid has void plots
	int numWorldPlots() const;

	inline int plotNum(int iX, int iY) const
	{
		if (iX == INVALID_PLOT_COORD || iY == INVALID_PLOT_COORD)
			return -1;
		return ((iY * getGridWidth()) + iX);
	}

	int plotX(int iIndex) const;
	int plotY(int iIndex) const;

	int maxPlotDistance();

	inline int getGridWidth() const
	{
		return m_iGridWidth;
	}
	inline int getGridHeight() const
	{
		return m_iGridHeight;
	}

	int getLandPlots();
	void changeLandPlots(int iChange);

	int getOwnedPlots();
	void changeOwnedPlots(int iChange);

	int getTopLatitude();
	int getBottomLatitude();

	inline bool isWrapX() const
	{
		return m_bWrapX;
	}

	inline bool isWrapY() const
	{
		return m_bWrapY;
	}

	// Globe maps: a Goldberg polyhedron instead of a flat grid (see CvGlobeTopology.h). NULL on flat maps, which then
	// run exactly as before. On a globe the plot grid is only storage: plots map one to one onto the globe's cells,
	// except the void plots, which have no cell, no neighbours and take no part in the game.
	inline const CvGlobeTopology* getGlobe() const
	{
		return m_pGlobe;
	}
	inline bool isGlobe() const
	{
		return m_pGlobe != NULL;
	}
	// Map scripts work on a flat map even when it is to become a globe. For them and their fractals: is a grid of this size
	// the whole of a world that is or will be a globe, and in which direction from its middle does a place of the grid lie?
	// Both answer for the globe itself too, so nobody else needs to know how the cells are stored.
	bool isRoundWorld(int iGridW, int iGridH) const;
	bool globeDirection(int iX, int iY, GlobeNet::Vec& kDirection) const;  // false on flat maps and for void plots
	// the place of the script's flat map that a globe reads for this direction, the world turned by so many columns
	int flatPlotUnder(const GlobeNet::Vec& kDirection, int iTurned, int iTopLatitude, int iBottomLatitude) const;
	// The plots a camera sees on the globe. fX, fY: the point of the grid it looks at, in columns and rows (a part of a hex
	// counts). kView: the camera's matrix, for places in the flat world seen from that point: x east, y north, z up. A plot is
	// in view when its middle comes out between the edges (x / depth, y / depth) or is less than a hex outside of them, and it
	// is not behind the horizon. pfnBall: for a globe of size N and a camera's height, how many times as large the ball is that
	// the ground is laid on for the picture (the slider for flatter ground); 1 the globe itself.
	struct GlobeView { double m[4][3]; double fLeft, fRight, fBottom, fTop; double (*pfnBall)(int iN, double fHeight); };
	void globePlotsInView(double fX, double fY, const GlobeView& kView, std::vector<int>& viPlots) const;
	int plotCell(int iX, int iY) const;     // the globe cell of a plot, -1 for a void plot (globe only)
	CvPlot* cellPlot(int iCell) const;      // the plot of a globe cell (globe only)
	// The one question whether a plot of the storage grid is no place of the world. Such a plot is never revealed, visible or
	// owned, has no yields, and belongs to no area, landmass or continent. False on flat maps.
	bool isVoidPlot(int iX, int iY) const;
	bool isVoidPlot(const CvPlot* pPlot) const;
	// Coordinates of a void plot, which only a script can come up with, become those of the cell shown there. Units and
	// cities take their place through this.
	void toWorld(int& iX, int& iY) const;
	void spreadContinentStyles();  // globe: for DefaultContinentStamper, and after loading
	void clearVoidPlots();  // after loading: saves of older versions have revealed void plots
	void recountRevealedPlots();  // and counted them for the teams
	// A map script asks for a globe of GP(iN,0) in its GetMapInitData, which must then return a 5N x (3N+7) grid
	// (GlobeNet::width, height). The request is consumed by the next map reset.
	// The flat 3D engine draws the grid as it lies, so the void plots near a cut of the net answer it as the cells one
	// would reach by walking on across the cut: ghosts. ghostSource is the plot a void plot shows, NULL if it shows none;
	// direction d in the grid there is direction (d + iTurn) % 6 of that plot. firstGhost and nextGhost list the plot
	// indices that show a plot, -1 at the end. Only the engine's interface reads these, never a rule.
	CvPlot* ghostSource(int iPlotIndex, int& iTurn) const;
	bool ghostNearNet(int iPlotIndex) const;  // at most two steps from a real cell
	int firstGhost(int iPlotIndex) const { return m_viGhostFirst.empty() ? -1 : m_viGhostFirst[iPlotIndex]; }
	int nextGhost(int iPlotIndex) const { return m_viGhostNext[iPlotIndex]; }
	// The storage plot where pFar is seen by someone walking on from pNear: pFar itself, or its ghost where a cut lies
	// between them. pFar too when they are more than four steps apart.
	CvPlot* seenFrom(const CvPlot* pNear, CvPlot* pFar) const;
	// Before the engine plays a combat: brings the two sides together on its flat ground when a cut lies between them.
	void showCombatTogether(CvCombatInfo& kInfo) const;
	CvPlot* gridNeighbor(int iX, int iY, DirectionTypes eDirection) const;  // the grid's own neighbour, void plots included
	static void SetPendingGlobe(int iN);
	static int GetPendingGlobe();
	// Globe rivers. A flat plot keeps its E, SE and SW edges and reads the others from its neighbours, which a seam's
	// turned frame breaks, so a globe keeps every river edge on both sides here. The flow is clockwise or not as seen
	// from each side's own plot. CvPlot's river functions read this on a globe.
	bool isGlobeRiverEdge(const CvPlot* pPlot, DirectionTypes eDirection) const;
	bool isGlobeRiverFlowClockwise(const CvPlot* pPlot, DirectionTypes eDirection) const;
	void setGlobeRiverEdge(CvPlot* pPlot, DirectionTypes eDirection, bool bRiver, bool bFlowClockwise);
	// The terrain the engine sees on a plot of the storage grid. Sea between two land plots' ghosts is coast there: the
	// engine traces its shores between land and coast and between coast and ocean, and one that does not close breaks it.
	TerrainTypes shownTerrain(const CvPlot* pPlot) const;

	WorldSizeTypes getWorldSize();
	ClimateTypes getClimate();
	SeaLevelTypes getSeaLevel();

	const CvWorldInfo& getWorldInfo() const;
	int getTradeRouteDistanceMod() const;  // the world size's; Huge's on a giant globe
	const CvClimateInfo& getClimateInfo() const;
	const CvSeaLevelInfo& getSeaLevelInfo() const;

	// Resources
	int getRandomResourceQuantity(ResourceTypes eIndex);

	int getNumResources(ResourceTypes eIndex);
	void changeNumResources(ResourceTypes eIndex, int iChange);
	void setNumResources(ResourceTypes eIndex);

	int getNumResourcesOnLand(ResourceTypes eIndex);
	void changeNumResourcesOnLand(ResourceTypes eIndex, int iChange);

	/// Plot accessors
	__forceinline CvPlot* plotByIndex(int iIndex) const
	{
		return (((iIndex >= 0) && (iIndex < (numPlots()))) ? &(m_pMapPlots[iIndex]) : NULL);
	}
	__forceinline CvPlot* plotByIndexUnchecked(int iIndex) const
	{
		return &m_pMapPlots[iIndex];
	}

	__forceinline CvPlot* plot(int iX, int iY) const
	{
		if ((iX == INVALID_PLOT_COORD) || (iY == INVALID_PLOT_COORD))
		{
			return NULL;
		}
		int iMapX = coordRange(iX, getGridWidth(), isWrapX());
		int iMapY = coordRange(iY, getGridHeight(), isWrapY());
		return ((isPlot(iMapX, iMapY)) ? &(m_pMapPlots[plotNum(iMapX, iMapY)]) : NULL);
	}
	__forceinline CvPlot* plotCheckInvalid(int iX, int iY) const
	{
		if ((iX == INVALID_PLOT_COORD) || (iY == INVALID_PLOT_COORD) || iX==-1 || iY==-1)
		{
			return NULL;
		}
		return &(m_pMapPlots[plotNum(iX, iY)]);
	}

	__forceinline CvPlot* plotUnchecked(int iX, int iY) const
	{
		return &(m_pMapPlots[plotNum(iX, iY)]);
	}
	CvPlot** getNeighborsUnchecked(const CvPlot* pPlot) const
	{
		return m_pPlotNeighbors + plotNum(pPlot->getX(), pPlot->getY())*(NUM_DIRECTION_TYPES + 2);
	}
	CvPlot** getNeighborsUnchecked(int iIndex) const
	{
		return m_pPlotNeighbors + iIndex*(NUM_DIRECTION_TYPES + 2);
	}

	CvPlot** getNeighborsShuffled(const CvPlot* pPlot);
	CvPlot* getNeighborUnchecked(int iX, int iY, DirectionTypes eDir) const
	{
		return m_pPlotNeighbors[plotNum(iX, iY)*(NUM_DIRECTION_TYPES + 2) + (int)eDir];
	}

	void PrecalcNeighbors();

	vector<int>& GetVisibilityScratchpad() { return m_vVisibilityScratchpad; }
	vector<int>& GetKnownVisibilityScratchpad() { return m_vKnownVisibilityScratchpad; }

	CvPlotManager& plotManager() { return m_kPlotManager; }
	DeferredFogPlots& deferredFogPlots() { return m_vDeferredFogPlots; }

	/// Areas
	int getIndexAfterLastArea();
	int getNumAreas();
	int getNumLandAreas();
	CvArea* getAreaById(int iID);
	CvArea* getAreaByIndex(int iIndex);
	CvArea* addArea();
	void deleteArea(int iID);
	CvArea* firstArea(int* pIterIdx, bool bRev=false);
	CvArea* nextArea(int* pIterIdx, bool bRev=false);

	void recalculateAreas();
	void calculateAreas();
	// Until a planned globe is one, its poles are the flat map's edges, where nothing meets. A script that counts its continents
	// must know which of them will be one: joins the areas or the landmasses that touch near a pole of the globe.
	void joinOverPoles(bool bLandmasses);

	// Landmasses
	int getNumLandmasses();
	CvLandmass* getLandmassById(int iID);
	CvLandmass* getLandmassByIndex(int iIndex);
	CvLandmass* addLandmass();
	void deleteLandmass(int iID);
	CvLandmass* firstLandmass(int* pIterIdx, bool bRev=false);
	CvLandmass* nextLandmass(int* pIterIdx, bool bRev=false);
	void recalculateLandmasses();
	bool takeFreshFromSave();
	void calculateLandmasses();

	// Continents
	CvContinent* getContinentById(int iID);
	CvContinent* addContinent();
	void recalculateContinents();

	// Rivers
	int GetNumRivers();
	CvRiver* GetRiverById(int iID);
	CvRiver* GetRiverByIndex(int iIndex);
	CvRiver* AddRiver();
	void DeleteRiver(int iID);
	CvRiver* FirstRiver(int* pIterIdx, bool bRev = false);
	CvRiver* NextRiver(int* pIterIdx, bool bRev = false);
	void RecalculateRivers();
	void CalculateRivers();
	void CreateRiverFrom(CvPlot* pPlot, DirectionTypes eDirection, CvRiver* pRiver);

	// Terrain counts
	int GetTerrainPlotCount(TerrainTypes eTerrain) const;
	void ChangeTerrainPlotCount(TerrainTypes eTerrain, int iChange);

	/// this is the default "continent stamper" a given lua map script can use it or not
	void DefaultContinentStamper();

	// Serialization:
	template<typename Map, typename Visitor>
	static void Serialize(Map& map, Visitor& visitor);
	void Read(FDataStream& kStream);
	void Write(FDataStream& kStream) const;
	GUID GetGUID() const
	{
		return m_guid;
	};

	int Validate();

	void rebuild(int iGridW, int iGridH, int iTopLatitude, int iBottomLatitude, bool bWrapX, bool bWrapY, WorldSizeTypes eWorldSize, ClimateTypes eClimate, SeaLevelTypes eSeaLevel);

	// Natural Wonders stuff
	int GetNumNaturalWonders() const;
	void ChangeNumNaturalWonders(int iChange);

	void DoPlaceNaturalWonders();

	void ChangeAIMapHint(int iMapHint);
	int GetAIMapHint();
	// End Natural Wonders stuff

	void LineOfSightChanged(const CvPlot* pPlot);
	const vector<CvPlot*>& GetPlotsAtRangeX(const CvPlot* pPlot, int iRange, bool bFromPlot, bool bWithLoS);

	int GetPopupCount(int iPlotIndex);
	void IncreasePopupCount(int iPlotIndex);

	int GetUnitKillCount(PlayerTypes ePlayer, int iPlotIndex);
	void IncrementUnitKillCount(PlayerTypes ePlayer, int iPlotIndex);
	void ExportUnitKillCount(PlayerTypes ePlayer);
	void DoKillCountDecay(float fDecayFactor = 0.98f);

protected:

	int m_iGridWidth;
	int m_iGridHeight;
	int m_iGridSize; // not serialized as it is always w*h
	int m_iLandPlots;
	int m_iOwnedPlots;
	int m_iTopLatitude;
	int m_iBottomLatitude;
	int m_iNumNaturalWonders;

	int m_iAIMapHints;	//unused on DLL side but exposed to lua

	bool m_bWrapX;
	bool m_bWrapY;

	bool m_bMapGenerated;
	bool m_bFreshFromSave; // read from a save, the landmasses not yet worked out; not saved

	CvEnumMap<ResourceTypes, int> m_paiNumResource;
	CvEnumMap<ResourceTypes, int> m_paiNumResourceOnLand;

	CvPlot* m_pMapPlots;
	CvGlobeTopology* m_pGlobe;			//globe maps only; owned
	bool m_bGlobeFarView;
	int m_iGlobeFarViewTurn;	//the turn it was last asked in, -1 not yet on this map
	int m_iGiantTradeDistanceMod;	//0 unless the globe is giant; not saved
	vector<unsigned short> m_vGlobeRiver;	//globe maps only: per plot, bit d a river on edge d, bit 8+d its flow clockwise
	vector<int> m_viGhostSource;			//globe maps only, not saved: see ghostSource
	vector<int> m_viGhostTurn;
	vector<int> m_viGhostRange;
	vector<int> m_viGhostFirst;
	vector<int> m_viGhostNext;
	CvPlot** m_pPlotNeighbors;			//precomputed neighbors for each plot
	CvPlot* m_apShuffledNeighbors[6];	//scratchpad for shuffled access to neighbors
	vector<int> m_vVisibilityScratchpad;
	vector<int> m_vKnownVisibilityScratchpad;

	uint8* m_pYields;
	uint8* m_pPlayerCityRadiusCount;
	uint8* m_pVisibilityCount;				//actual vis count
	uint8* m_pVisibilityCountThisTurnMax;	//maximum vis count this turn
	uint8* m_pKnownVisibilityCount;         //current player's known vis count
	char*  m_pRevealedOwner;
	bool*  m_pIsImpassable;
	bool* m_pIsStrategic;
	bool* m_pRevealed;
	char* m_pRevealedImprovementType;
	char* m_pRevealedRouteType;
	bool* m_pResourceForceReveal;
	char* m_pHumanPlannedRouteState;

	TContainer<CvArea> m_areas;
	TContainer<CvLandmass> m_landmasses;
	TContainer<CvContinent> m_continents;
	TContainer<CvRiver> m_rivers;

	vector<int> m_viTerrainPlotCounts;

	//store non-zero values outside of CvPlot because it will be zero almost all the time
	typedef map<int, vector<unsigned char>> PlotInvisibleVisibilityLookup;
	map<TeamTypes, PlotInvisibleVisibilityLookup> m_invisibleVisibilityCount;

	GUID m_guid;

	CvPlotManager	m_kPlotManager;

	DeferredFogPlots m_vDeferredFogPlots; // don't serialize me

	//caching some semi-static data, not serialized
	typedef vector<vector<CvPlot*>> PlotNeighborLookup;
	PlotNeighborLookup m_vPlotsWithLineOfSightFromPlot2;
	PlotNeighborLookup m_vPlotsWithLineOfSightFromPlot3;
	PlotNeighborLookup m_vPlotsWithLineOfSightToPlot2;
	PlotNeighborLookup m_vPlotsWithLineOfSightToPlot3;
	PlotNeighborLookup m_vPlotsAtRange2;
	PlotNeighborLookup m_vPlotsAtRange3;
	vector<CvPlot*>	   m_vPlotsShared; //for rare usecases which don't merit a dedicated cache

	map<int, int> m_plotPopupCount; //not serialized

	// player -> plot index -> number of owned units killed
	UnitKillCount killCount;
};

void UpdatePlotLayoutBatched(CvPlot& kPlot, bool bDebug);
void UpdateDeferredLayout();
bool IsMapLayoutHeld(bool bDebug);
bool ContinueDeferredLayout();
void GetDeferredLayoutProgress(int& iDone, int& iTotal);

#endif
