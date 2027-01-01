#pragma once
#ifndef CV_GLOBE_TOPOLOGY_H
#define CV_GLOBE_TOPOLOGY_H

// Goldberg polyhedron GP(N,0) as a cell graph: the topology of a globe map.
//
// 10N^2+2 cells, of which 12 are pentagons (the icosahedron's corners) and the rest hexagons. Every corner touches
// exactly 3 cells, as on a flat hex map. All rule-facing answers come from integer lattice math, so they are the same
// on x86, x64 and in multiplayer. Doubles give positions, for the renderer, map generation and soft estimates.
//
// Directions are the game's DirectionTypes order (NE, E, SE, SW, W, NW: clockwise). A pentagon has one direction with
// no neighbour, exactly like a plot on the edge of a flat map. Crossing a cut of the net turns the frame by a multiple of
// 60 degrees, so "the opposite direction" of a step is backDirection(), not (d+3)%6.
//
// Local charts: for every cell, the cells within CHART_RADIUS laid out in the game's hex-space offsets (the axes of
// plotXY and the city plot tables), built by a breadth-first search that carries the frame. The offset of a cell in a
// chart is exact: its hex length equals the true distance from the center. Offsets between two non-center cells are
// not (near a pentagon), so code must never subtract two chart offsets; it asks distance() instead.
//
// Storage: the game keeps plots in a W x H grid. Here that grid is 5N x (3N+7) and holds the unfolded globe of
// CvGlobeNet.h. The plots between its polar triangles are void: no cell, no neighbours. For the game's flat 3D engine
// they show the cells on the other side of the cut (shownCell).
//
// Pure C++03 with no game dependencies, so the same file builds into the DLL and into the native checks.

#include <vector>
#include "CvGlobeNet.h"

class CvGlobeTopology
{
public:
	enum
	{
		NUM_DIRECTIONS = 6,
		NO_CELL = -1,
		CHART_RADIUS = 12,
		CHART_SIZE = 1 + 3 * CHART_RADIUS * (CHART_RADIUS + 1), // cells of a hexagon of that radius: 469
		MIN_N = GlobeNet::MIN_N,
		MAX_N = GlobeNet::MAX_N,  // 16,002 cells
	};

	CvGlobeTopology();

	// Builds GP(iN,0). False (and an empty topology) if iN is out of range or a self-check fails.
	bool init(int iN);
	void clear();
	bool isValid() const { return m_iN > 0; }

	int getN() const { return m_iN; }
	int numCells() const { return m_iNumCells; }
	int numPentagons() const { return 12; }

	// --- neighbours, in DirectionTypes order
	int neighbor(int iCell, int iDirection) const { return m_aiNeighbor[iCell * NUM_DIRECTIONS + iDirection]; }
	// The direction from neighbor(iCell, iDirection) back to iCell; -1 if there is no neighbour.
	int backDirection(int iCell, int iDirection) const { return m_aiBack[iCell * NUM_DIRECTIONS + iDirection]; }
	int degree(int iCell) const { return m_aiDegree[iCell]; }
	bool isPentagon(int iCell) const { return m_aiDegree[iCell] == 5; }
	// The direction with no neighbour at a pentagon, -1 at a hexagon.
	int missingDirection(int iCell) const;
	// The direction from iCell to an adjacent iOther, -1 if they are not adjacent.
	int directionTo(int iCell, int iOther) const;

	// --- exact distance in steps, by the minimum over the icosahedron's face unfoldings
	int distance(int iCellA, int iCellB) const { return distance(m_aCellPlace[iCellA], m_aCellPlace[iCellB]); }
	// the same between two plots of the storage grid, for plotDistance; -1 if one is void or out of range
	int storageDistance(int iXA, int iYA, int iXB, int iYB) const
	{
		const int iW = storageWidth(), iH = storageHeight();
		if (iXA < 0 || iYA < 0 || iXA >= iW || iYA >= iH || iXB < 0 || iYB < 0 || iXB >= iW || iYB >= iH)
			return -1;
		const FacePlace& a = m_aStoragePlace[iYA * iW + iXA];
		const FacePlace& b = m_aStoragePlace[iYB * iW + iXB];
		return (a.iFace < 0 || b.iFace < 0) ? -1 : distance(a, b);
	}
	// the largest distance from any pentagon to any cell: the map's span, for code that scales by the longest trip
	int diameter() const { return m_iDiameter; }

	// --- local charts, in hex-space offsets (iDX along E, iDY along NE), out to CHART_RADIUS
	// NO_CELL if the offset is out of range or falls into the gap a pentagon leaves.
	int chartCell(int iCenter, int iDX, int iDY) const;
	// The offset of iCell in iCenter's chart; false if it is farther than CHART_RADIUS.
	bool chartOffset(int iCenter, int iCell, int& iDX, int& iDY) const;

	// --- storage chart (the game's plot grid)
	int storageWidth() const { return GlobeNet::width(m_iN); }
	int storageHeight() const { return GlobeNet::height(m_iN); }
	int cellAtStorage(int iX, int iY) const  // NO_CELL for void plots and out-of-range coordinates
	{
		if (iX < 0 || iY < 0 || iX >= storageWidth() || iY >= storageHeight())
			return NO_CELL;
		return m_aiStorageCell[iY * storageWidth() + iX];
	}
	// The cell the flat 3D engine sees at a grid place: the cell itself, or at a void plot the cell one reaches by walking
	// on across the cut. Direction d in the grid there is direction (d + iTurn) % 6 of the cell.
	int shownCell(int iX, int iY, int& iTurn) const;
	int storageX(int iCell) const { return m_aiStorageX[iCell]; }
	int storageY(int iCell) const { return m_aiStorageY[iCell]; }

	// --- geometry (for the renderer, map generation and soft heuristics; never for rule decisions)
	void position(int iCell, double& x, double& y, double& z) const;  // unit vector
	void positionAt(double fColumn, double fRow, double& x, double& y, double& z) const;  // the same for any point of the storage grid
	int latitude(int iCell) const { return m_aiLatitude[iCell]; }      // whole degrees, -90..90
	int longitude(int iCell) const { return m_aiLongitude[iCell]; }    // whole degrees, -180..179

	// A hash of the neighbour table: the same on every build that agrees on the topology.
	unsigned int tableHash() const;

	// --- hex-space helpers shared with the checks
	static int hexLength(int iDX, int iDY)  // the game's hexDistance
	{
		const int iSum = iDX + iDY;
		return ((iDX >= 0 ? iDX : -iDX) + (iDY >= 0 ? iDY : -iDY) + (iSum >= 0 ? iSum : -iSum)) / 2;
	}
	static int chartIndex(int iDX, int iDY);  // index into a chart, -1 outside the radius
	static void chartIndexOffset(int iIndex, int& iDX, int& iDY);

private:
	// A place on a face, in steps from the face's first vertex along its first and second edge (120 degrees apart).
	struct FacePlace
	{
		short iFace, iX, iY;
	};
	// Where a place of the end face lies in the start face's plane: (iX + x * iXX + y * iXY, iY + x * iYX + y * iYY).
	struct Unfolding
	{
		int iX, iXX, iXY;
		int iY, iYX, iYY;
	};

	int distance(const FacePlace& a, const FacePlace& b) const
	{
		const int iPair = a.iFace * 20 + b.iFace;
		int iBest = 1 << 30;
		for (int n = m_aiPairStart[iPair]; n < m_aiPairStart[iPair + 1]; n++)
		{
			const Unfolding& u = m_aUnfoldings[n];
			const int iDX = u.iX + b.iX * u.iXX + b.iY * u.iXY - a.iX;
			const int iDY = u.iY + b.iX * u.iYX + b.iY * u.iYY - a.iY;
			const int iLength = hexLength(iDX, -iDY);  // these axes stand 120 degrees apart, the game's 60
			if (iLength < iBest)
				iBest = iLength;
		}
		return iBest;
	}

	void buildCells();
	bool buildNeighbors();
	void buildFaces();
	void buildCharts();
	static void initChartIndex();

	int cellWeight(int iCell, int iVertex) const;

	int m_iN;
	int m_iDiameter;
	int m_iNumCells;

	std::vector<int> m_aiNeighbor;   // numCells * 6
	std::vector<int> m_aiBack;       // numCells * 6
	std::vector<int> m_aiDegree;
	std::vector<int> m_aiKey;        // packed barycentric weights over the icosahedron's vertices
	std::vector<double> m_afPos;     // numCells * 3
	std::vector<int> m_aiLatitude;
	std::vector<int> m_aiLongitude;
	std::vector<int> m_aiStorageX;
	std::vector<int> m_aiStorageY;
	std::vector<int> m_aiStorageCell;  // storageWidth * storageHeight
	std::vector<int> m_aiGhostCell;    // the same size: shownCell
	std::vector<int> m_aiGhostTurn;

	// faces: 20 sorted vertex triples; per cell its place on one of the faces it lies on (any: the unfoldings know the rest)
	int m_aaiFace[20][3];
	std::vector<FacePlace> m_aCellPlace;
	std::vector<FacePlace> m_aStoragePlace;  // the same per plot of the storage grid, face -1 where void
	std::vector<Unfolding> m_aUnfoldings;
	int m_aiPairStart[20 * 20 + 1];      // unfoldings of the ordered face pair (a, b) are [start[a*20+b], start[a*20+b+1])

	std::vector<short> m_asChart;   // numCells * CHART_SIZE, NO_CELL where empty
};

#endif
