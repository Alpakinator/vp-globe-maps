// The precompiled header comes first, unguarded: the DLL build skips everything above it. tools/globe/check.sh
// compiles a copy of this file next to an empty stub of it.
#include "CvGameCoreDLLPCH.h"
#include "CvGlobeTopology.h"

#include <cmath>
#include <algorithm>
#include <map>

// See CvGlobeTopology.h. The construction follows the Python prototype in civ5-headless/notes/globe/proto (gp.py,
// charts.py, global_dist.py), which verified it against breadth-first search for N = 4..32.

namespace
{
	// Icosahedron vertices: 0 north pole, 1..5 upper ring, 6..10 lower ring (36 degrees turned), 11 south pole.
	enum { NORTH = 0, SOUTH = 11, NUM_VERTICES = 12, NUM_FACES = 20, UNFOLD_STEPS = 5 };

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

	inline int hexLength120(int x, int y)
	{
		int ax = x < 0 ? -x : x;
		int ay = y < 0 ? -y : y;
		int axy = (x - y) < 0 ? (y - x) : (x - y);
		return std::max(ax, std::max(ay, axy));
	}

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
	m_aiLatitude.clear(); m_aiLongitude.clear(); m_aiStorageX.clear(); m_aiStorageY.clear(); m_aiStorageCell.clear();
	m_aiCellFaceStart.clear(); m_aiCellFace.clear(); m_aUnfoldings.clear(); m_asChart.clear();
	m_aiCellFaceWeight.clear();
}

int CvGlobeTopology::hexLength(int iDX, int iDY)
{
	if ((iDX >= 0) == (iDY >= 0))
		return (iDX >= 0 ? iDX : -iDX) + (iDY >= 0 ? iDY : -iDY);
	int iAX = iDX >= 0 ? iDX : -iDX;
	int iAY = iDY >= 0 ? iDY : -iDY;
	return iAX >= iAY ? iAX : iAY;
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

int CvGlobeTopology::keyOf(int iDiamond, int iI, int iJ) const
{
	const int* dm = g_aaiDiamond[iDiamond];
	const int N = m_iN;
	if (iI >= iJ)
		return packKey(dm[0], N - iI, dm[1], iI - iJ, dm[3], iJ);
	return packKey(dm[0], N - iJ, dm[2], iJ - iI, dm[3], iI);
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
	const int C = m_iNumCells;
	m_aiKey.resize(C);
	m_afPos.resize(C * 3);
	m_aiLatitude.resize(C);
	m_aiLongitude.resize(C);
	m_aiStorageX.resize(C);
	m_aiStorageY.resize(C);
	m_aiStorageCell.assign(storageWidth() * storageHeight(), NO_CELL);

	for (int d = 0; d < 10; d++)
		for (int i = 0; i < N; i++)
			for (int j = 0; j < N; j++)
			{
				const int c = d * N * N + i * N + j;
				m_aiKey[c] = keyOf(d, i, j);
				m_aiStorageX[c] = (d % 5) * N + i;
				m_aiStorageY[c] = (d / 5) * N + j;
			}
	m_aiKey[C - 2] = packKey(NORTH, N, 0, 0, 0, 0);
	m_aiKey[C - 1] = packKey(SOUTH, N, 0, 0, 0, 0);
	m_aiStorageX[C - 2] = 0; m_aiStorageY[C - 2] = 2 * N;
	m_aiStorageX[C - 1] = 1; m_aiStorageY[C - 1] = 2 * N;

	for (int c = 0; c < C; c++)
	{
		m_aiStorageCell[m_aiStorageY[c] * storageWidth() + m_aiStorageX[c]] = c;

		Vec3 p;
		for (int v = 0; v < NUM_VERTICES; v++)
		{
			int w = cellWeight(c, v);
			if (w)
				p = p + g_aVertex[v] * (double)w;
		}
		p = p.unit();
		m_afPos[c * 3 + 0] = p.x;
		m_afPos[c * 3 + 1] = p.y;
		m_afPos[c * 3 + 2] = p.z;

		double fLat = std::asin(std::max(-1.0, std::min(1.0, p.z))) * 180.0 / PI;
		double fLon = std::atan2(p.y, p.x) * 180.0 / PI;
		int iLat = (int)std::floor(fLat + 0.5);
		int iLon = (int)std::floor(fLon + 0.5);
		if (iLon >= 180) iLon -= 360;
		m_aiLatitude[c] = iLat;
		m_aiLongitude[c] = iLon;
	}
}

bool CvGlobeTopology::buildNeighbors()
{
	const int N = m_iN;
	const int C = m_iNumCells;

	std::map<int, int> keyToCell;
	for (int c = 0; c < C; c++)
	{
		if (!keyToCell.insert(std::make_pair(m_aiKey[c], c)).second)
			return false;  // two cells with one lattice point: the ownership rule is broken
	}

	// adjacency from the closed diamonds: every lattice edge lies inside some closed diamond
	std::vector< std::vector<int> > adj(C);
	const int aiStep[3][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 } };
	for (int d = 0; d < 10; d++)
		for (int i = 0; i <= N; i++)
			for (int j = 0; j <= N; j++)
			{
				std::map<int, int>::const_iterator ia = keyToCell.find(keyOf(d, i, j));
				if (ia == keyToCell.end())
					return false;  // a lattice point with no owner
				const int a = ia->second;
				for (int s = 0; s < 3; s++)
				{
					const int i2 = i + aiStep[s][0], j2 = j + aiStep[s][1];
					if (i2 > N || j2 > N)
						continue;
					std::map<int, int>::const_iterator ib = keyToCell.find(keyOf(d, i2, j2));
					if (ib == keyToCell.end())
						return false;
					const int b = ib->second;
					if (std::find(adj[a].begin(), adj[a].end(), b) == adj[a].end())
					{
						adj[a].push_back(b);
						adj[b].push_back(a);
					}
				}
			}

	m_aiNeighbor.assign(C * 6, NO_CELL);
	m_aiBack.assign(C * 6, -1);
	m_aiDegree.assign(C, 0);

	for (int c = 0; c < C; c++)
	{
		const std::vector<int>& nb = adj[c];
		const int iDeg = (int)nb.size();
		if (iDeg != 5 && iDeg != 6)
			return false;

		const Vec3 p(m_afPos[c * 3], m_afPos[c * 3 + 1], m_afPos[c * 3 + 2]);
		int iRef = NO_CELL;
		if (c < C - 2)
		{
			const int d = c / (N * N), i = (c / N) % N, j = c % N;
			iRef = keyToCell[keyOf(d, i + 1, j)];
		}
		else
			iRef = *std::min_element(nb.begin(), nb.end());
		if (std::find(nb.begin(), nb.end(), iRef) == nb.end())
			return false;

		// tangent frame at p with e1 toward the reference neighbour; angles counterclockwise seen from outside
		const Vec3 pr(m_afPos[iRef * 3], m_afPos[iRef * 3 + 1], m_afPos[iRef * 3 + 2]);
		Vec3 e1 = pr - p;
		e1 = (e1 - p * e1.dot(p)).unit();
		const Vec3 e2 = p.cross(e1);

		std::vector< std::pair<double, int> > order;
		for (int k = 0; k < iDeg; k++)
		{
			const int q = nb[k];
			double fAng = 0;
			if (q != iRef)
			{
				const Vec3 v = Vec3(m_afPos[q * 3], m_afPos[q * 3 + 1], m_afPos[q * 3 + 2]) - p;
				fAng = std::atan2(v.dot(e2), v.dot(e1));
				if (fAng < 0)
					fAng += 2 * PI;
			}
			order.push_back(std::make_pair(fAng, q));
		}
		std::sort(order.begin(), order.end());
		if (order[0].second != iRef)
			return false;
		// the neighbours sit about 60 (or 72) degrees apart; a gap under 30 means the order is not safe
		for (int k = 0; k < iDeg; k++)
		{
			double fNext = (k + 1 < iDeg) ? order[k + 1].first : 2 * PI;
			if (fNext - order[k].first < PI / 6)
				return false;
		}

		int aiSlotOf[6];
		if (iDeg == 6)
		{
			for (int k = 0; k < 6; k++)
				aiSlotOf[k] = k;
		}
		else
		{
			// pentagon: keep slot 0 on the reference and leave out the slot that fits the five angles worst
			double fBest = 1e30, fSecond = 1e30;
			int iBestNull = -1;
			for (int iNull = 1; iNull < 6; iNull++)
			{
				double fErr = 0;
				int k = 0;
				for (int s = 0; s < 6; s++)
				{
					if (s == iNull)
						continue;
					double e = order[k].first - (PI / 3) * s;
					fErr += e * e;
					k++;
				}
				if (fErr < fBest) { fSecond = fBest; fBest = fErr; iBestNull = iNull; }
				else if (fErr < fSecond) fSecond = fErr;
			}
			if (fSecond - fBest < 0.05)
				return false;
			int k = 0;
			for (int s = 0; s < 6; s++)
				if (s != iBestNull)
					aiSlotOf[k++] = s;
		}
		for (int k = 0; k < iDeg; k++)
			m_aiNeighbor[c * 6 + dirOfSlot(aiSlotOf[k])] = order[k].second;
		m_aiDegree[c] = iDeg;
	}

	for (int c = 0; c < C; c++)
		for (int dir = 0; dir < 6; dir++)
		{
			const int q = m_aiNeighbor[c * 6 + dir];
			if (q == NO_CELL)
				continue;
			for (int t = 0; t < 6; t++)
				if (m_aiNeighbor[q * 6 + t] == c)
				{
					m_aiBack[c * 6 + dir] = t;
					break;
				}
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

			Unfolding u;
			for (int k = 0; k < 3; k++)
			{
				u.aiX[k] = fr.aiX[m_aaiFace[f][k]];
				u.aiY[k] = fr.aiY[m_aaiFace[f][k]];
			}
			std::vector<Unfolding>& list = aaPair[f0 * NUM_FACES + f];
			bool bDup = false;
			for (size_t n = 0; n < list.size() && !bDup; n++)
			{
				bool bSame = true;
				for (int k = 0; k < 3; k++)
					if (list[n].aiX[k] != u.aiX[k] || list[n].aiY[k] != u.aiY[k])
						bSame = false;
				bDup = bSame;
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
	m_aUnfoldings.clear();
	for (int p = 0; p < NUM_FACES * NUM_FACES; p++)
	{
		m_aiPairStart[p] = (int)m_aUnfoldings.size();
		m_aUnfoldings.insert(m_aUnfoldings.end(), aaPair[p].begin(), aaPair[p].end());
	}
	m_aiPairStart[NUM_FACES * NUM_FACES] = (int)m_aUnfoldings.size();

	// the faces each cell lies on, with its weights over the face's three vertices
	m_aiCellFaceStart.assign(m_iNumCells + 1, 0);
	m_aiCellFace.clear();
	m_aiCellFaceWeight.clear();
	for (int c = 0; c < m_iNumCells; c++)
	{
		m_aiCellFaceStart[c] = (int)m_aiCellFace.size();
		for (int f = 0; f < NUM_FACES; f++)
		{
			int iSum = 0;
			int aiW[3];
			for (int k = 0; k < 3; k++)
			{
				aiW[k] = cellWeight(c, m_aaiFace[f][k]);
				iSum += aiW[k];
			}
			if (iSum != m_iN)
				continue;
			m_aiCellFace.push_back(f);
			for (int k = 0; k < 3; k++)
				m_aiCellFaceWeight.push_back(aiW[k]);
		}
	}
	m_aiCellFaceStart[m_iNumCells] = (int)m_aiCellFace.size();
}

int CvGlobeTopology::distance(int iCellA, int iCellB) const
{
	if (iCellA == iCellB)
		return 0;
	int iBest = 1 << 30;
	const int aiCanonX[3] = { 0, 1, 1 };
	const int aiCanonY[3] = { 0, 0, 1 };
	for (int ea = m_aiCellFaceStart[iCellA]; ea < m_aiCellFaceStart[iCellA + 1]; ea++)
	{
		const int fa = m_aiCellFace[ea];
		const int* wa = &m_aiCellFaceWeight[ea * 3];
		const int ax = wa[0] * aiCanonX[0] + wa[1] * aiCanonX[1] + wa[2] * aiCanonX[2];
		const int ay = wa[0] * aiCanonY[0] + wa[1] * aiCanonY[1] + wa[2] * aiCanonY[2];
		for (int eb = m_aiCellFaceStart[iCellB]; eb < m_aiCellFaceStart[iCellB + 1]; eb++)
		{
			const int fb = m_aiCellFace[eb];
			const int* wb = &m_aiCellFaceWeight[eb * 3];
			const int iPair = fa * NUM_FACES + fb;
			for (int n = m_aiPairStart[iPair]; n < m_aiPairStart[iPair + 1]; n++)
			{
				const Unfolding& u = m_aUnfoldings[n];
				const int bx = wb[0] * u.aiX[0] + wb[1] * u.aiX[1] + wb[2] * u.aiX[2];
				const int by = wb[0] * u.aiY[0] + wb[1] * u.aiY[1] + wb[2] * u.aiY[2];
				const int h = hexLength120(bx - ax, by - ay);
				if (h < iBest)
					iBest = h;
			}
		}
	}
	return iBest;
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

int CvGlobeTopology::cellAtStorage(int iX, int iY) const
{
	if (iX < 0 || iY < 0 || iX >= storageWidth() || iY >= storageHeight())
		return NO_CELL;
	return m_aiStorageCell[iY * storageWidth() + iX];
}

void CvGlobeTopology::position(int iCell, double& x, double& y, double& z) const
{
	x = m_afPos[iCell * 3];
	y = m_afPos[iCell * 3 + 1];
	z = m_afPos[iCell * 3 + 2];
}

void CvGlobeTopology::address(int iCell, int& iDiamond, int& iI, int& iJ) const
{
	const int N = m_iN;
	if (iCell >= 10 * N * N)
	{
		iDiamond = (iCell == 10 * N * N) ? -1 : -2;
		iI = iJ = 0;
		return;
	}
	iDiamond = iCell / (N * N);
	iI = (iCell / N) % N;
	iJ = iCell % N;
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
