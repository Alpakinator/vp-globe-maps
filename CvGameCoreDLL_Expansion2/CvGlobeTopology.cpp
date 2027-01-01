// The precompiled header comes first, unguarded: the DLL build skips everything above it. tools/globe/check.sh
// compiles a copy of this file next to an empty stub of it.
#include "CvGameCoreDLLPCH.h"
#include "CvGlobeTopology.h"

#include <cmath>
#include <algorithm>

// See CvGlobeTopology.h, and CvGlobeNet.h for the grid's layout.

namespace
{
	// Icosahedron vertices: 0 north pole, 1..5 upper ring, 6..10 lower ring (36 degrees turned), 11 south pole.
	enum { NORTH = 0, SOUTH = 11, NUM_VERTICES = 12, NUM_FACES = 20, UNFOLD_STEPS = 5, PRUNE_STEPS = 4 };

	struct Vec3
	{
		double x, y, z;
		Vec3() : x(0), y(0), z(0) {}
		Vec3(double a, double b, double c) : x(a), y(b), z(c) {}
		Vec3 operator+(const Vec3& o) const { return Vec3(x + o.x, y + o.y, z + o.z); }
		Vec3 operator-(const Vec3& o) const { return Vec3(x - o.x, y - o.y, z - o.z); }
		Vec3 operator*(double s) const { return Vec3(x * s, y * s, z * s); }
		double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
		Vec3 cross(const Vec3& o) const { return Vec3(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x); }
		Vec3 unit() const { double l = std::sqrt(dot(*this)); return Vec3(x / l, y / l, z / l); }
	};

	const double PI = 3.14159265358979323846;

	Vec3 g_aVertex[NUM_VERTICES];
	int g_aaiDiamond[10][4];  // O, A, B, F: i runs O->A, j runs O->B, F = A+B-O
	bool g_bIcoReady = false;

	int U(int k) { return 1 + ((k % 5) + 5) % 5; }
	int L(int k) { return 6 + ((k % 5) + 5) % 5; }

	void initIcosahedron()
	{
		if (g_bIcoReady)
			return;
		const double fLat = std::atan(0.5);
		g_aVertex[NORTH] = Vec3(0, 0, 1);
		for (int k = 0; k < 5; k++)
		{
			const double fLonU = 2 * PI * k / 5;
			const double fLonL = fLonU + PI / 5;
			g_aVertex[1 + k] = Vec3(std::cos(fLat) * std::cos(fLonU), std::cos(fLat) * std::sin(fLonU), std::sin(fLat));
			g_aVertex[6 + k] = Vec3(std::cos(fLat) * std::cos(fLonL), std::cos(fLat) * std::sin(fLonL), -std::sin(fLat));
		}
		g_aVertex[SOUTH] = Vec3(0, 0, -1);

		for (int k = 0; k < 5; k++)
		{
			int* up = g_aaiDiamond[k];
			up[0] = U(k); up[1] = NORTH; up[2] = L(k); up[3] = U(k + 1);
			int* lo = g_aaiDiamond[5 + k];
			lo[0] = L(k); lo[1] = U(k + 1); lo[2] = SOUTH; lo[3] = L(k + 1);
		}
		// orient each diamond so that (A-O) x (B-O) points outward; then (1,0), (1,1), (0,1) run counterclockwise
		for (int d = 0; d < 10; d++)
		{
			int* dm = g_aaiDiamond[d];
			const Vec3& O = g_aVertex[dm[0]];
			const Vec3 a = g_aVertex[dm[1]] - O;
			const Vec3 b = g_aVertex[dm[2]] - O;
			if (a.cross(b).dot(O) < 0)
				std::swap(dm[1], dm[2]);
		}
		g_bIcoReady = true;
	}

	// a key is up to three (vertex, weight) entries sorted by vertex, 10 bits each: vertex * 64 + weight
	int packKey(int v0, int w0, int v1, int w1, int v2, int w2)
	{
		int av[3] = { v0, v1, v2 };
		int aw[3] = { w0, w1, w2 };
		// sort by vertex (three elements)
		for (int a = 0; a < 3; a++)
			for (int b = a + 1; b < 3; b++)
				if (av[b] < av[a]) { std::swap(av[a], av[b]); std::swap(aw[a], aw[b]); }
		int iKey = 0, iShift = 0;
		for (int k = 0; k < 3; k++)
		{
			if (aw[k] <= 0)
				continue;
			iKey |= (av[k] * 64 + aw[k]) << iShift;
			iShift += 10;
		}
		return iKey;
	}

	// one partial face path of the unfolding search
	struct UnfoldFrame
	{
		int aiPath[UNFOLD_STEPS + 1];
		int iLen;
		int aiX[NUM_VERTICES];
		int aiY[NUM_VERTICES];
		bool abPlaced[NUM_VERTICES];
	};

	// The game's hex-space step of each DirectionTypes value: NE, E, SE, SW, W, NW.
	const int s_aiDirDX[6] = { 0, 1, 1, 0, -1, -1 };
	const int s_aiDirDY[6] = { 1, 0, -1, -1, 0, 1 };

	// Counterclockwise slot s (0 = E) to the game's clockwise direction.
	inline int dirOfSlot(int s) { return (1 - s + 6) % 6; }

	// chart index tables, shared by every topology
	enum { CR = CvGlobeTopology::CHART_RADIUS, CW = 2 * CvGlobeTopology::CHART_RADIUS + 1 };
	int s_aiChartIndex[CW * CW];
	int s_aiChartDX[CvGlobeTopology::CHART_SIZE];
	int s_aiChartDY[CvGlobeTopology::CHART_SIZE];
	int s_aiRingStart[CR + 2];
	bool s_bChartIndexReady = false;
}

CvGlobeTopology::CvGlobeTopology()
	: m_iN(0)
	, m_iDiameter(0)
	, m_iNumCells(0)
{
	for (int i = 0; i <= NUM_FACES * NUM_FACES; i++)
		m_aiPairStart[i] = 0;
}

void CvGlobeTopology::clear()
{
	m_iN = 0;
	m_iNumCells = 0;
	m_iDiameter = 0;
	m_aiNeighbor.clear(); m_aiBack.clear(); m_aiDegree.clear(); m_aiKey.clear(); m_afPos.clear();
	m_aiLatitude.clear(); m_aiLongitude.clear(); m_aiStorageX.clear(); m_aiStorageY.clear(); m_aiStorageCell.clear(); m_aiGhostCell.clear(); m_aiGhostTurn.clear();
	m_aCellPlace.clear(); m_aStoragePlace.clear(); m_aUnfoldings.clear(); m_asChart.clear();
}

void CvGlobeTopology::initChartIndex()
{
	if (s_bChartIndexReady)
		return;
	for (int i = 0; i < CW * CW; i++)
		s_aiChartIndex[i] = -1;
	int iNext = 0;
	for (int r = 0; r <= CR; r++)
	{
		s_aiRingStart[r] = iNext;
		for (int dy = CR; dy >= -CR; dy--)
			for (int dx = -CR; dx <= CR; dx++)
				if (hexLength(dx, dy) == r)
				{
					s_aiChartIndex[(dy + CR) * CW + (dx + CR)] = iNext;
					s_aiChartDX[iNext] = dx;
					s_aiChartDY[iNext] = dy;
					iNext++;
				}
	}
	s_aiRingStart[CR + 1] = iNext;
	s_bChartIndexReady = true;
}

int CvGlobeTopology::chartIndex(int iDX, int iDY)
{
	if (iDX < -CR || iDX > CR || iDY < -CR || iDY > CR)
		return -1;
	return s_aiChartIndex[(iDY + CR) * CW + (iDX + CR)];
}

void CvGlobeTopology::chartIndexOffset(int iIndex, int& iDX, int& iDY)
{
	iDX = s_aiChartDX[iIndex];
	iDY = s_aiChartDY[iIndex];
}

int CvGlobeTopology::cellWeight(int iCell, int iVertex) const
{
	int iKey = m_aiKey[iCell];
	for (int k = 0; k < 3; k++)
	{
		int e = (iKey >> (10 * k)) & 1023;
		if (e == 0)
			break;
		if (e / 64 == iVertex)
			return e % 64;
	}
	return 0;
}

bool CvGlobeTopology::init(int iN)
{
	clear();
	if (iN < MIN_N || iN > MAX_N)
		return false;

	initIcosahedron();
	initChartIndex();

	m_iN = iN;
	m_iNumCells = 10 * iN * iN + 2;

	buildCells();
	if (!buildNeighbors())
	{
		clear();
		return false;
	}
	buildFaces();
	buildCharts();
	for (int iP = 0; iP < m_iNumCells; iP++)
	{
		if (!isPentagon(iP))
			continue;
		for (int iC = 0; iC < m_iNumCells; iC++)
			m_iDiameter = std::max(m_iDiameter, distance(iP, iC));
	}
	return true;
}

void CvGlobeTopology::buildCells()
{
	const int N = m_iN;
	const int W = storageWidth(), H = storageHeight();
	m_aiStorageCell.assign(W * H, NO_CELL);
	m_aiGhostCell.assign(W * H, NO_CELL);
	m_aiGhostTurn.assign(W * H, 0);

	// the cells are the net's points that stand for themselves, numbered in the grid's order
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			int q, r, cx, cy, t;
			GlobeNet::toLattice(x, y, q, r);
			GlobeNet::canonical(N, q, r, cx, cy, t);
			m_aiGhostTurn[y * W + x] = t;
			if (cx != x || cy != y)
				continue;
			const int c = (int)m_aiStorageX.size();
			m_aiStorageCell[y * W + x] = c;
			m_aiStorageX.push_back(x);
			m_aiStorageY.push_back(y);

			int iTurn, iRegion, iColumn, iType, k;
			GlobeNet::resolve(N, q, r, iTurn, iRegion, iColumn);
			double w[3];
			GlobeNet::faceOf(N, q, r, iRegion, iColumn, iType, k, w);
			int aiV[3];
			switch (iType)
			{
			case 0: aiV[0] = U(k + 1); aiV[1] = U(k + 2); aiV[2] = NORTH; break;
			case 1: aiV[0] = L(k); aiV[1] = L(k + 1); aiV[2] = U(k + 1); break;
			case 2: aiV[0] = U(k + 1); aiV[1] = U(k + 2); aiV[2] = L(k + 1); break;
			default: aiV[0] = L(k); aiV[1] = L(k + 1); aiV[2] = SOUTH; break;
			}
			int aiW[3];
			for (int i = 0; i < 3; i++)
				aiW[i] = (int)std::floor(w[i] * N + 0.5);
			m_aiKey.push_back(packKey(aiV[0], aiW[0], aiV[1], aiW[1], aiV[2], aiW[2]));

			// sin and cos come from the system's C runtime, whose last bits differ between Windows and Wine and between
			// processors. Rounded to 2^-29 the table is the same everywhere (no place of any size lies near enough to a border).
			GlobeNet::Vec p = GlobeNet::toSphere(N, q, r);
			const double fUnit = 536870912.0;
			p.x = std::floor(p.x * fUnit + 0.5) / fUnit;
			p.y = std::floor(p.y * fUnit + 0.5) / fUnit;
			p.z = std::floor(p.z * fUnit + 0.5) / fUnit;
			m_afPos.push_back(p.x);
			m_afPos.push_back(p.y);
			m_afPos.push_back(p.z);
			int iLat = (int)std::floor(std::asin(std::max(-1.0, std::min(1.0, p.z))) * 180.0 / PI + 0.5);
			int iLon = (int)std::floor(std::atan2(p.y, p.x) * 180.0 / PI + 0.5);
			if (iLon >= 180) iLon -= 360;
			m_aiLatitude.push_back(iLat);
			m_aiLongitude.push_back(iLon);
		}

	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
		{
			int q, r, cx, cy, t;
			GlobeNet::toLattice(x, y, q, r);
			GlobeNet::canonical(N, q, r, cx, cy, t);
			m_aiGhostCell[y * W + x] = m_aiStorageCell[cy * W + cx];
		}
}

bool CvGlobeTopology::buildNeighbors()
{
	const int N = m_iN;
	const int C = m_iNumCells;
	if ((int)m_aiStorageX.size() != C)
		return false;

	m_aiNeighbor.assign(C * 6, NO_CELL);
	m_aiBack.assign(C * 6, -1);
	m_aiDegree.assign(C, 0);
	for (int c = 0; c < C; c++)
	{
		int* nb = &m_aiNeighbor[c * 6];
		for (int d = 0; d < 6; d++)
		{
			int x, y, b;
			GlobeNet::neighbor(N, m_aiStorageX[c], m_aiStorageY[c], d, x, y, b);
			const int q = cellAtStorage(x, y);
			if (q == NO_CELL || q == c)
				return false;
			// a pentagon meets one neighbour from both sides of its gap: the later direction is the missing one
			bool bSeen = false;
			for (int e = 0; e < d; e++)
				if (nb[e] == q)
					bSeen = true;
			if (bSeen)
				continue;
			nb[d] = q;
			m_aiDegree[c]++;
		}
		if (m_aiDegree[c] != 5 && m_aiDegree[c] != 6)
			return false;
	}

	for (int c = 0; c < C; c++)
		for (int dir = 0; dir < 6; dir++)
		{
			const int q = m_aiNeighbor[c * 6 + dir];
			if (q == NO_CELL)
				continue;
			m_aiBack[c * 6 + dir] = directionTo(q, c);
			if (m_aiBack[c * 6 + dir] < 0)
				return false;
		}
	return true;
}

void CvGlobeTopology::buildFaces()
{
	// the 20 faces, as sorted vertex triples, in sorted order
	std::vector< std::vector<int> > faces;
	for (int d = 0; d < 10; d++)
	{
		const int* dm = g_aaiDiamond[d];
		for (int h = 0; h < 2; h++)
		{
			std::vector<int> f(3);
			f[0] = dm[0]; f[1] = dm[1 + h]; f[2] = dm[3];
			std::sort(f.begin(), f.end());
			if (std::find(faces.begin(), faces.end(), f) == faces.end())
				faces.push_back(f);
		}
	}
	std::sort(faces.begin(), faces.end());
	for (int f = 0; f < NUM_FACES; f++)
		for (int k = 0; k < 3; k++)
			m_aaiFace[f][k] = faces[f][k];

	std::vector<int> aiFaceAdj[NUM_FACES];
	for (int a = 0; a < NUM_FACES; a++)
		for (int b = 0; b < NUM_FACES; b++)
		{
			if (a == b)
				continue;
			int iShared = 0;
			for (int x = 0; x < 3; x++)
				for (int y = 0; y < 3; y++)
					if (m_aaiFace[a][x] == m_aaiFace[b][y])
						iShared++;
			if (iShared == 2)
				aiFaceAdj[a].push_back(b);
		}

	// every simple face path of up to UNFOLD_STEPS steps from each face, unfolded flat (no vertex placed twice)
	std::vector<Unfolding> aaPair[NUM_FACES * NUM_FACES];
	for (int f0 = 0; f0 < NUM_FACES; f0++)
	{
		std::vector<UnfoldFrame> stack;
		UnfoldFrame start;
		start.iLen = 1;
		start.aiPath[0] = f0;
		for (int v = 0; v < NUM_VERTICES; v++) { start.abPlaced[v] = false; start.aiX[v] = start.aiY[v] = 0; }
		const int aiCanonX[3] = { 0, 1, 1 };
		const int aiCanonY[3] = { 0, 0, 1 };
		for (int k = 0; k < 3; k++)
		{
			const int v = m_aaiFace[f0][k];
			start.abPlaced[v] = true;
			start.aiX[v] = aiCanonX[k];
			start.aiY[v] = aiCanonY[k];
		}
		stack.push_back(start);
		while (!stack.empty())
		{
			UnfoldFrame fr = stack.back();
			stack.pop_back();
			const int f = fr.aiPath[fr.iLen - 1];

			const int* aiV = m_aaiFace[f];
			Unfolding u;
			u.iX = fr.aiX[aiV[0]]; u.iXX = fr.aiX[aiV[1]] - fr.aiX[aiV[0]]; u.iXY = fr.aiX[aiV[2]] - fr.aiX[aiV[1]];
			u.iY = fr.aiY[aiV[0]]; u.iYX = fr.aiY[aiV[1]] - fr.aiY[aiV[0]]; u.iYY = fr.aiY[aiV[2]] - fr.aiY[aiV[1]];
			std::vector<Unfolding>& list = aaPair[f0 * NUM_FACES + f];
			bool bDup = false;
			for (size_t n = 0; n < list.size() && !bDup; n++)
			{
				const Unfolding& o = list[n];
				bDup = o.iX == u.iX && o.iXX == u.iXX && o.iXY == u.iXY && o.iY == u.iY && o.iYX == u.iYX && o.iYY == u.iYY;
			}
			if (!bDup)
				list.push_back(u);

			if (fr.iLen > UNFOLD_STEPS)
				continue;
			for (size_t n = 0; n < aiFaceAdj[f].size(); n++)
			{
				const int h = aiFaceAdj[f][n];
				bool bOnPath = false;
				for (int k = 0; k < fr.iLen; k++)
					if (fr.aiPath[k] == h)
						bOnPath = true;
				if (bOnPath)
					continue;
				int iU = -1, iV = -1, iW = -1, iW2 = -1;
				for (int k = 0; k < 3; k++)
				{
					const int v = m_aaiFace[f][k];
					bool bInH = (v == m_aaiFace[h][0] || v == m_aaiFace[h][1] || v == m_aaiFace[h][2]);
					if (bInH) { if (iU < 0) iU = v; else iV = v; }
					else iW = v;
				}
				for (int k = 0; k < 3; k++)
				{
					const int v = m_aaiFace[h][k];
					if (v != iU && v != iV)
						iW2 = v;
				}
				if (fr.abPlaced[iW2])
					continue;
				UnfoldFrame next = fr;
				next.aiPath[next.iLen++] = h;
				next.abPlaced[iW2] = true;
				next.aiX[iW2] = fr.aiX[iU] + fr.aiX[iV] - fr.aiX[iW];
				next.aiY[iW2] = fr.aiY[iU] + fr.aiY[iV] - fr.aiY[iW];
				stack.push_back(next);
			}
		}
	}
	// of each pair's unfoldings, distance() gets those without which some two places would come out too far apart. Places
	// PRUNE_STEPS to an edge find the same ones as every size's cells do (tools/globe/check.sh).
	m_aUnfoldings.clear();
	for (int p = 0; p < NUM_FACES * NUM_FACES; p++)
	{
		m_aiPairStart[p] = (int)m_aUnfoldings.size();
		const std::vector<Unfolding>& list = aaPair[p];
		std::vector< std::vector<int> > aaiLength(list.size());
		for (size_t n = 0; n < list.size(); n++)
		{
			const Unfolding& u = list[n];
			for (int ax = 0; ax <= PRUNE_STEPS; ax++)
				for (int ay = 0; ay <= ax; ay++)
					for (int bx = 0; bx <= PRUNE_STEPS; bx++)
						for (int by = 0; by <= bx; by++)
							aaiLength[n].push_back(hexLength(u.iX * PRUNE_STEPS + bx * u.iXX + by * u.iXY - ax, ay - (u.iY * PRUNE_STEPS + bx * u.iYX + by * u.iYY)));
		}
		std::vector<bool> abKept(list.size(), true);
		for (size_t n = list.size(); n-- > 0; )
		{
			bool bNeeded = false;
			for (size_t i = 0; i < aaiLength[n].size() && !bNeeded; i++)
			{
				bNeeded = true;
				for (size_t o = 0; o < list.size() && bNeeded; o++)
					if (o != n && abKept[o] && aaiLength[o][i] <= aaiLength[n][i])
						bNeeded = false;
			}
			abKept[n] = bNeeded;
		}
		for (size_t n = 0; n < list.size(); n++)
		{
			if (!abKept[n])
				continue;
			Unfolding u = list[n];
			u.iX *= m_iN;
			u.iY *= m_iN;
			m_aUnfoldings.push_back(u);
		}
	}
	m_aiPairStart[NUM_FACES * NUM_FACES] = (int)m_aUnfoldings.size();

	m_aCellPlace.resize(m_iNumCells);
	for (int c = 0; c < m_iNumCells; c++)
		for (int f = 0; f < NUM_FACES; f++)
		{
			const int w0 = cellWeight(c, m_aaiFace[f][0]), w1 = cellWeight(c, m_aaiFace[f][1]), w2 = cellWeight(c, m_aaiFace[f][2]);
			if (w0 + w1 + w2 != m_iN)
				continue;
			m_aCellPlace[c].iFace = (short)f;
			m_aCellPlace[c].iX = (short)(w1 + w2);
			m_aCellPlace[c].iY = (short)w2;
			break;
		}
	const FacePlace kVoid = { -1, 0, 0 };
	m_aStoragePlace.assign(m_aiStorageCell.size(), kVoid);
	for (int c = 0; c < m_iNumCells; c++)
		m_aStoragePlace[m_aiStorageY[c] * storageWidth() + m_aiStorageX[c]] = m_aCellPlace[c];
}

void CvGlobeTopology::buildCharts()
{
	const int C = m_iNumCells;
	m_asChart.assign((size_t)C * CHART_SIZE, (short)NO_CELL);

	std::vector<int> aiDist(C, -1);
	std::vector<int> aiFrame(C, 0);
	std::vector<int> aiPosX(C, 0), aiPosY(C, 0);
	std::vector<char> abPlaced(C, 0);
	std::vector<int> touched;
	std::vector<int> layer, next;
	// first proposal of each newly found cell in this layer
	std::vector<int> aiPropX(C), aiPropY(C), aiPropF(C);

	for (int center = 0; center < C; center++)
	{
		short* chart = &m_asChart[(size_t)center * CHART_SIZE];
		touched.clear();
		layer.clear();
		aiDist[center] = 0; aiFrame[center] = 0; aiPosX[center] = 0; aiPosY[center] = 0; abPlaced[center] = 1;
		touched.push_back(center);
		chart[0] = (short)center;
		layer.push_back(center);

		for (int d = 1; d <= CHART_RADIUS; d++)
		{
			next.clear();
			for (size_t n = 0; n < layer.size(); n++)
			{
				const int c = layer[n];
				if (!abPlaced[c])
					continue;
				const int fc = aiFrame[c];
				for (int s = 0; s < 6; s++)  // counterclockwise from E, as the prototype
				{
					const int dir = dirOfSlot(s);
					const int q = m_aiNeighbor[c * 6 + dir];
					if (q == NO_CELL)
						continue;
					if (aiDist[q] >= 0 && aiDist[q] < d)
						continue;
					if (aiDist[q] < 0)
					{
						aiDist[q] = d;
						abPlaced[q] = 0;
						touched.push_back(q);
						next.push_back(q);
						const int cd = (dir - fc + 6) % 6;  // the step in the chart's directions
						aiPropX[q] = aiPosX[c] + s_aiDirDX[cd];
						aiPropY[q] = aiPosY[c] + s_aiDirDY[cd];
						const int t = m_aiBack[c * 6 + dir];
						const int rot = (t - dir - 3 + 12) % 6;
						aiPropF[q] = (fc + rot) % 6;
					}
				}
			}
			for (size_t n = 0; n < next.size(); n++)
			{
				const int q = next[n];
				const int idx = chartIndex(aiPropX[q], aiPropY[q]);
				if (idx >= 0 && chart[idx] == (short)NO_CELL)
				{
					chart[idx] = (short)q;
					abPlaced[q] = 1;
					aiPosX[q] = aiPropX[q];
					aiPosY[q] = aiPropY[q];
					aiFrame[q] = aiPropF[q];
				}
			}
			layer.swap(next);
		}
		for (size_t n = 0; n < touched.size(); n++)
		{
			aiDist[touched[n]] = -1;
			abPlaced[touched[n]] = 0;
		}
	}
}

int CvGlobeTopology::chartCell(int iCenter, int iDX, int iDY) const
{
	const int idx = chartIndex(iDX, iDY);
	if (idx < 0)
		return NO_CELL;
	return m_asChart[(size_t)iCenter * CHART_SIZE + idx];
}

bool CvGlobeTopology::chartOffset(int iCenter, int iCell, int& iDX, int& iDY) const
{
	const int d = distance(iCenter, iCell);
	if (d > CHART_RADIUS)
		return false;
	const short* chart = &m_asChart[(size_t)iCenter * CHART_SIZE];
	for (int idx = s_aiRingStart[d]; idx < s_aiRingStart[d + 1]; idx++)
		if (chart[idx] == (short)iCell)
		{
			iDX = s_aiChartDX[idx];
			iDY = s_aiChartDY[idx];
			return true;
		}
	return false;
}

int CvGlobeTopology::missingDirection(int iCell) const
{
	if (m_aiDegree[iCell] != 5)
		return -1;
	for (int d = 0; d < 6; d++)
		if (m_aiNeighbor[iCell * 6 + d] == NO_CELL)
			return d;
	return -1;
}

int CvGlobeTopology::directionTo(int iCell, int iOther) const
{
	for (int d = 0; d < 6; d++)
		if (m_aiNeighbor[iCell * 6 + d] == iOther)
			return d;
	return -1;
}

int CvGlobeTopology::shownCell(int iX, int iY, int& iTurn) const
{
	iTurn = 0;
	if (iX < 0 || iY < 0 || iX >= storageWidth() || iY >= storageHeight())
		return NO_CELL;
	iTurn = m_aiGhostTurn[iY * storageWidth() + iX];
	return m_aiGhostCell[iY * storageWidth() + iX];
}

void CvGlobeTopology::position(int iCell, double& x, double& y, double& z) const
{
	x = m_afPos[iCell * 3];
	y = m_afPos[iCell * 3 + 1];
	z = m_afPos[iCell * 3 + 2];
}

void CvGlobeTopology::positionAt(double fColumn, double fRow, double& x, double& y, double& z) const
{
	double q, r;
	GlobeNet::toLattice(fColumn, fRow, q, r);
	const GlobeNet::Vec p = GlobeNet::toSphere(m_iN, q, r);
	x = p.x;
	y = p.y;
	z = p.z;
}

unsigned int CvGlobeTopology::tableHash() const
{
	unsigned int h = 2166136261u;
	for (size_t i = 0; i < m_aiNeighbor.size(); i++)
	{
		h ^= (unsigned int)(m_aiNeighbor[i] + 1);
		h *= 16777619u;
	}
	return h;
}
