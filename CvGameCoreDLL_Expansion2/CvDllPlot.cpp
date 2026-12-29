/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */

#include "CvGameCoreDLLPCH.h"
#include "CvDllPlot.h"
#include "CvDllContext.h"
#include "CvDllCity.h"
#include "CvDllUnit.h"

CvDllPlot::CvDllPlot(CvPlot* pPlot)
	: m_uiRefCount(1)
	, m_pPlot(pPlot)
{
	ASSERT(pPlot != NULL, "SHOULD NOT HAPPEN");
}
//------------------------------------------------------------------------------
CvDllPlot::~CvDllPlot()
{
}
//------------------------------------------------------------------------------
// The plot whose ground the engine sees here: this one, or on a globe the cell across the cut that a void plot shows
// (CvMap::ghostSource). Cities, units, resources and improvements are not shown twice.
const CvPlot* CvDllPlot::Shown() const
{
	int iTurn = 0;
	const CvPlot* pSource = GC.getMap().ghostSource(m_pPlot->GetPlotIndex(), iTurn);
	return pSource ? pSource : m_pPlot;
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsShownRiver(DirectionTypes eGridDirection, bool bOwn) const
{
	int iTurn = 0;
	const CvPlot* pSource = GC.getMap().ghostSource(m_pPlot->GetPlotIndex(), iTurn);
	// Only beside the net: the engine's builder of rivers and fields has no room for a river's bend outside the map's
	// first and last rows, and farther into a gap the ghosts of its two sides meet and their rivers do not join.
	if (pSource && (!GC.getMap().ghostNearNet(m_pPlot->GetPlotIndex()) || GC.getMap().gridSeamEdge(m_pPlot->getX(), m_pPlot->getY(), eGridDirection)))
		return false;
	return pSource ? GC.getMap().isGlobeRiverEdge(pSource, (DirectionTypes)((eGridDirection + iTurn) % NUM_DIRECTION_TYPES)) : bOwn;
}
//------------------------------------------------------------------------------
FlowDirectionTypes CvDllPlot::ShownRiverFlow(DirectionTypes eGridDirection, FlowDirectionTypes eClockwise, FlowDirectionTypes eCounter, FlowDirectionTypes eOwn) const
{
	int iTurn = 0;
	const CvPlot* pSource = GC.getMap().ghostSource(m_pPlot->GetPlotIndex(), iTurn);
	if (!pSource)
		return eOwn;
	if (!IsShownRiver(eGridDirection, false))
		return NO_FLOWDIRECTION;
	const DirectionTypes eDirection = (DirectionTypes)((eGridDirection + iTurn) % NUM_DIRECTION_TYPES);
	return GC.getMap().isGlobeRiverFlowClockwise(pSource, eDirection) ? eClockwise : eCounter;
}
//------------------------------------------------------------------------------
void* CvDllPlot::QueryInterface(GUID guidInterface)
{
	if(guidInterface == ICvUnknown::GetInterfaceId() ||
	        guidInterface == ICvPlot1::GetInterfaceId())
	{
		IncrementReference();
		return this;
	}

	return NULL;
}
//------------------------------------------------------------------------------
unsigned int CvDllPlot::IncrementReference()
{
	++m_uiRefCount;
	return m_uiRefCount;
}
//------------------------------------------------------------------------------
unsigned int CvDllPlot::DecrementReference()
{
	if(m_uiRefCount == 1)
	{
		delete this;
		return 0;
	}
	else
	{
		--m_uiRefCount;
		return m_uiRefCount;
	}
}
//------------------------------------------------------------------------------
unsigned int CvDllPlot::GetReferenceCount() const
{
	return m_uiRefCount;
}
//------------------------------------------------------------------------------
void CvDllPlot::Destroy()
{
	DecrementReference();
}
//------------------------------------------------------------------------------
void CvDllPlot::operator delete(void* p)
{
	CvDllGameContext::Free(p);
}
//------------------------------------------------------------------------------
void* CvDllPlot::operator new(size_t bytes)
{
	return CvDllGameContext::Allocate(bytes);
}
//------------------------------------------------------------------------------
CvPlot* CvDllPlot::GetInstance()
{
	return m_pPlot;
}
//------------------------------------------------------------------------------
TeamTypes CvDllPlot::GetTeam() const
{
	return Shown()->getTeam();
}
//------------------------------------------------------------------------------
FogOfWarModeTypes CvDllPlot::GetActiveFogOfWarMode() const
{
	return Shown()->GetActiveFogOfWarMode();
}
//------------------------------------------------------------------------------
void CvDllPlot::UpdateCenterUnit()
{
	m_pPlot->updateCenterUnit();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsAdjacent(ICvPlot1* pPlot) const
{
	CvPlot* pkPlot = (pPlot != NULL)? static_cast<CvDllPlot*>(pPlot)->GetInstance() : NULL;
	return m_pPlot->isAdjacent(pkPlot);
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsRiver() const
{
	return Shown()->isRiver();
}
//------------------------------------------------------------------------------
ICvPlot1* CvDllPlot::GetNeighboringPlot(DirectionTypes eDirection) const
{
	CvPlot* pkPlot = GC.getMap().isGlobe() ? GC.getMap().gridNeighbor(m_pPlot->getX(), m_pPlot->getY(), eDirection) : m_pPlot->getNeighboringPlot(eDirection);
	return (NULL != pkPlot)? new CvDllPlot(pkPlot) : NULL;
}
//------------------------------------------------------------------------------
int CvDllPlot::GetBuildTime(BuildTypes eBuild, PlayerTypes ePlayer) const
{
	return m_pPlot->getBuildTime(eBuild, ePlayer);
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsVisible(TeamTypes eTeam, bool bDebug) const
{
	return Shown()->isVisible(eTeam, bDebug);
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsCity() const
{
	return m_pPlot->isCity();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsEnemyCity(ICvUnit1* pUnit) const
{
	CvUnit* pkUnit = (NULL != pUnit)? static_cast<CvDllUnit*>(pUnit)->GetInstance() : NULL;
	if(pkUnit != NULL)
		return m_pPlot->isEnemyCity(*pkUnit);
	else
		return false;
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsFighting() const
{
	return m_pPlot->isFighting();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsTradeRoute(PlayerTypes ePlayer) const
{
	return m_pPlot->IsCityConnection(ePlayer);
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsImpassable() const
{
	if (Shown()->getOwner() != NO_PLAYER)
		return Shown()->isImpassable(GET_PLAYER(Shown()->getOwner()).getTeam());

	return Shown()->isImpassable(BARBARIAN_TEAM);
}
//------------------------------------------------------------------------------
void CvDllPlot::GetPosition(int& iX, int& iY) const
{
	iX = m_pPlot->getX();
	iY = m_pPlot->getY();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsNEOfRiver() const
{
	return IsShownRiver(DIRECTION_SOUTHWEST, m_pPlot->isNEOfRiver());
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsWOfRiver() const
{
	return IsShownRiver(DIRECTION_EAST, m_pPlot->isWOfRiver());
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsNWOfRiver() const
{
	return IsShownRiver(DIRECTION_SOUTHEAST, m_pPlot->isNWOfRiver());
}
//------------------------------------------------------------------------------
FlowDirectionTypes CvDllPlot::GetRiverEFlowDirection() const
{
	return ShownRiverFlow(DIRECTION_EAST, FLOWDIRECTION_SOUTH, FLOWDIRECTION_NORTH, m_pPlot->getRiverEFlowDirection());
}
//------------------------------------------------------------------------------
FlowDirectionTypes CvDllPlot::GetRiverSEFlowDirection() const
{
	return ShownRiverFlow(DIRECTION_SOUTHEAST, FLOWDIRECTION_SOUTHWEST, FLOWDIRECTION_NORTHEAST, m_pPlot->getRiverSEFlowDirection());
}
//------------------------------------------------------------------------------
FlowDirectionTypes CvDllPlot::GetRiverSWFlowDirection() const
{
	return ShownRiverFlow(DIRECTION_SOUTHWEST, FLOWDIRECTION_NORTHWEST, FLOWDIRECTION_SOUTHEAST, m_pPlot->getRiverSWFlowDirection());
}
//------------------------------------------------------------------------------
PlayerTypes CvDllPlot::GetOwner() const
{
	return Shown()->getOwner();
}
//------------------------------------------------------------------------------
PlotTypes CvDllPlot::GetPlotType() const
{
	return Shown()->getPlotType();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsWater() const
{
	return Shown()->isWater();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsHills() const
{
	return Shown()->isHills();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsOpenGround() const
{
	return Shown()->isOpenGround();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsMountain() const
{
	return Shown()->isMountain();
}
//------------------------------------------------------------------------------
TerrainTypes CvDllPlot::GetTerrainType() const
{
	return Shown()->getTerrainType();
}
//------------------------------------------------------------------------------
FeatureTypes CvDllPlot::GetFeatureType() const
{
	return Shown()->getFeatureType();
}
//------------------------------------------------------------------------------
ResourceTypes CvDllPlot::GetResourceType(TeamTypes eTeam) const
{
	return m_pPlot->getResourceType(eTeam);
}
//------------------------------------------------------------------------------
int CvDllPlot::GetNumResource() const
{
	return m_pPlot->getNumResource();
}
//------------------------------------------------------------------------------
ImprovementTypes CvDllPlot::GetImprovementType() const
{
	return m_pPlot->getImprovementType();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsImprovementPillaged() const
{
	return m_pPlot->IsImprovementPillaged();
}
//------------------------------------------------------------------------------
GenericWorldAnchorTypes CvDllPlot::GetWorldAnchor() const
{
	return m_pPlot->GetWorldAnchor();
}
//------------------------------------------------------------------------------
int CvDllPlot::GetWorldAnchorData() const
{
	return m_pPlot->GetWorldAnchorData();
}
//------------------------------------------------------------------------------
RouteTypes CvDllPlot::GetRouteType() const
{
	return Shown()->getRouteType();
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsRoutePillaged() const
{
	return Shown()->IsRoutePillaged();
}
//------------------------------------------------------------------------------
ICvCity1* CvDllPlot::GetPlotCity() const
{
	CvCity* pkCity = m_pPlot ? m_pPlot->getPlotCity() : NULL;
	return (NULL != pkCity)? new CvDllCity(pkCity) : NULL;
}
//------------------------------------------------------------------------------
ICvCity1* CvDllPlot::GetWorkingCity() const
{
	CvCity* pkCity = m_pPlot ? m_pPlot->getEffectiveOwningCity() : NULL;
	return (NULL != pkCity)? new CvDllCity(pkCity) : NULL;
}
//------------------------------------------------------------------------------
bool CvDllPlot::IsRevealed(TeamTypes eTeam, bool bDebug) const
{
	return Shown()->isRevealed(eTeam, bDebug);
}
//------------------------------------------------------------------------------
ImprovementTypes CvDllPlot::GetRevealedImprovementType(TeamTypes eTeam, bool bDebug) const
{
	return m_pPlot->getRevealedImprovementType(eTeam, bDebug);
}
//------------------------------------------------------------------------------
int CvDllPlot::GetBuildProgress(BuildTypes eBuild) const
{
	return m_pPlot->getBuildProgress(eBuild);
}
//------------------------------------------------------------------------------
bool CvDllPlot::GetAnyBuildProgress() const
{
	return m_pPlot->getAnyBuildProgress();
}
//------------------------------------------------------------------------------
void CvDllPlot::UpdateLayout(bool bDebug)
{
	UpdatePlotLayoutBatched(*m_pPlot, bDebug);
}
//------------------------------------------------------------------------------
ICvUnit1* CvDllPlot::GetCenterUnit()
{
	CvUnit* pkUnit = m_pPlot->getCenterUnit();
	return (NULL != pkUnit)? new CvDllUnit(pkUnit) : NULL;
}
//------------------------------------------------------------------------------
int CvDllPlot::GetNumUnits() const
{
	return m_pPlot->getNumUnits();
}
//------------------------------------------------------------------------------
ICvUnit1* CvDllPlot::GetUnitByIndex(int iIndex) const
{
	CvUnit* pkUnit = m_pPlot->getUnitByIndex(iIndex);
	return (NULL != pkUnit)? new CvDllUnit(pkUnit) : NULL;
}
//------------------------------------------------------------------------------
void CvDllPlot::AddUnit(ICvUnit1* pUnit, bool bUpdate)
{
	CvUnit* pkUnit = (NULL != pUnit)? static_cast<CvDllUnit*>(pUnit)->GetInstance() : NULL;
	// units on another map layer (trade units) are not in the plot's unit list, same as in CvUnit::setXY
	if (pkUnit && pkUnit->GetMapLayer() != DEFAULT_UNIT_MAP_LAYER)
	{
		GC.getMap().plotManager().AddUnit(pkUnit->GetIDInfo(), m_pPlot->getX(), m_pPlot->getY(), pkUnit->GetMapLayer());
		if (bUpdate)
			m_pPlot->updateCenterUnit();
		return;
	}
	m_pPlot->addUnit(pkUnit, bUpdate);
}
//------------------------------------------------------------------------------
void CvDllPlot::RemoveUnit(ICvUnit1* pUnit, bool bUpdate)
{
	CvUnit* pkUnit = (NULL != pUnit)? static_cast<CvDllUnit*>(pUnit)->GetInstance() : NULL;
	// units on another map layer (trade units) are not in the plot's unit list, same as in CvUnit::setXY
	if (pkUnit && pkUnit->GetMapLayer() != DEFAULT_UNIT_MAP_LAYER)
	{
		GC.getMap().plotManager().RemoveUnit(pkUnit->GetIDInfo(), m_pPlot->getX(), m_pPlot->getY(), pkUnit->GetMapLayer());
		if (bUpdate)
			m_pPlot->updateCenterUnit();
		return;
	}
	// the game calls this only after a unit sync check has changed the unit's coordinates, to move the unit from its
	// old plot to the new one: the unit is no longer at this plot, so skip the position check
	m_pPlot->removeUnit(pkUnit, bUpdate, false);
}
//------------------------------------------------------------------------------
const IDInfo* CvDllPlot::NextUnitNode(const IDInfo* pNode) const
{
	return m_pPlot->nextUnitNode(pNode);
}
//------------------------------------------------------------------------------
IDInfo* CvDllPlot::NextUnitNode(IDInfo* pNode)
{
	return m_pPlot->nextUnitNode(pNode);
}
//------------------------------------------------------------------------------
IDInfo* CvDllPlot::HeadUnitNode()
{
	return m_pPlot->headUnitNode();
}
//------------------------------------------------------------------------------
int CvDllPlot::GetPlotIndex() const
{
	return m_pPlot->GetPlotIndex();
}
//------------------------------------------------------------------------------
char CvDllPlot::GetContinentType() const
{
	return Shown()->GetContinentType();
}
//------------------------------------------------------------------------------
FAutoArchive& CvDllPlot::GetSyncArchive()
{
	return m_pPlot->getSyncArchive();
}
//------------------------------------------------------------------------------