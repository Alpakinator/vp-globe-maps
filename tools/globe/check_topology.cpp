// Native checks of CvGlobeTopology against breadth-first search.
//   tools/globe/check.sh [N ...]          default: every shipped size plus small ones
// Exit code 0 when every check passes. Run it after any change to CvGlobeTopology.
#include "../../CvGameCoreDLL_Expansion2/CvGlobeTopology.h"

#include <cstdio>
#include <cstdlib>
#include <vector>
#include <ctime>

static int g_iFailures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { if (g_iFailures++ < 20) { std::printf("  FAIL: " __VA_ARGS__); std::printf("\n"); } } } while (0)

static const int s_aiDX[6] = { 0, 1, 1, 0, -1, -1 };
static const int s_aiDY[6] = { 1, 0, -1, -1, 0, 1 };

static void bfs(const CvGlobeTopology& g, int iSrc, std::vector<int>& dist)
{
	dist.assign(g.numCells(), -1);
	std::vector<int> queue;
	queue.reserve(g.numCells());
	dist[iSrc] = 0;
	queue.push_back(iSrc);
	for (size_t h = 0; h < queue.size(); h++)
	{
		const int c = queue[h];
		for (int d = 0; d < 6; d++)
		{
			const int q = g.neighbor(c, d);
			if (q >= 0 && dist[q] < 0)
			{
				dist[q] = dist[c] + 1;
				queue.push_back(q);
			}
		}
	}
}

// Neighbour-table hashes, the same under 64-bit SSE and 32-bit x87 builds (checked 2026-11-25). A change here means
// the topology changed: saves and multiplayer across builds would disagree.
static unsigned int expectedHash(int N)
{
	switch (N)
	{
	case 2: return 0x4dec98a6u; case 3: return 0x7ec6abfbu; case 4: return 0xfb51b90au; case 8: return 0x1d2e6082u;
	case 10: return 0xf77d38e6u; case 14: return 0xfab1f50eu; case 17: return 0x99516503u; case 20: return 0xd012902au;
	case 26: return 0xe211f4c6u; case 32: return 0x33a866d2u; case 41: return 0x64a5e813u;
	default: return 0;
	}
}

static bool adjacent(const CvGlobeTopology& g, int a, int b)
{
	return g.directionTo(a, b) >= 0;
}

static void checkN(int N, int iDistSources)
{
	const clock_t t0 = clock();
	CvGlobeTopology g;
	if (!g.init(N))
	{
		CHECK(false, "init(%d) failed", N);
		return;
	}
	const double fInit = double(clock() - t0) / CLOCKS_PER_SEC;
	const int C = g.numCells();
	const int iFail0 = g_iFailures;

	CHECK(expectedHash(N) == 0 || expectedHash(N) == g.tableHash(), "N=%d table hash %08x, pinned %08x", N, g.tableHash(), expectedHash(N));

	// 1. counts, degrees, symmetry, back directions
	CHECK(C == 10 * N * N + 2, "N=%d cells %d", N, C);
	int iPent = 0, iEdges2 = 0;
	for (int c = 0; c < C; c++)
	{
		int iDeg = 0;
		for (int d = 0; d < 6; d++)
		{
			const int q = g.neighbor(c, d);
			if (q < 0) continue;
			iDeg++;
			const int t = g.backDirection(c, d);
			CHECK(t >= 0 && g.neighbor(q, t) == c, "N=%d back of %d dir %d", N, c, d);
			for (int e = d + 1; e < 6; e++)
				CHECK(g.neighbor(c, e) != q, "N=%d cell %d lists %d twice", N, c, q);
		}
		CHECK(iDeg == g.degree(c), "N=%d degree of %d", N, c);
		CHECK(iDeg == 5 || iDeg == 6, "N=%d cell %d has degree %d", N, c, iDeg);
		if (iDeg == 5) iPent++;
		iEdges2 += iDeg;
	}
	CHECK(iPent == 12, "N=%d pentagons %d", N, iPent);

	// 2. corners: consecutive directions (skipping a pentagon's gap) are adjacent, every corner touches 3 cells,
	//    every edge lies in exactly 2 corners, and V - E + F = 2 on the dual
	long iCorners3 = 0;
	for (int c = 0; c < C; c++)
	{
		std::vector<int> ring;
		for (int d = 0; d < 6; d++)
			if (g.neighbor(c, d) >= 0)
				ring.push_back(g.neighbor(c, d));
		for (size_t k = 0; k < ring.size(); k++)
		{
			const int a = ring[k], b = ring[(k + 1) % ring.size()];
			CHECK(adjacent(g, a, b), "N=%d cell %d: consecutive neighbours %d and %d not adjacent", N, c, a, b);
			iCorners3++;
		}
		// each edge (c,q): exactly two common neighbours
		for (int d = 0; d < 6; d++)
		{
			const int q = g.neighbor(c, d);
			if (q < 0) continue;
			int iCommon = 0;
			for (int e = 0; e < 6; e++)
			{
				const int r = g.neighbor(c, e);
				if (r >= 0 && r != q && adjacent(g, q, r))
					iCommon++;
			}
			CHECK(iCommon == 2, "N=%d edge %d-%d in %d corners", N, c, q, iCommon);
		}
	}
	const long V = iCorners3 / 3, E = iEdges2 / 2, F = C;
	CHECK(V - E + F == 2, "N=%d Euler V-E+F = %ld", N, V - E + F);

	// 3. storage chart round trip
	int iVoid = 0;
	for (int y = 0; y < g.storageHeight(); y++)
		for (int x = 0; x < g.storageWidth(); x++)
		{
			const int c = g.cellAtStorage(x, y);
			if (c < 0) { iVoid++; continue; }
			CHECK(g.storageX(c) == x && g.storageY(c) == y, "N=%d storage of %d", N, c);
		}
	CHECK(iVoid == g.storageWidth() * g.storageHeight() - C, "N=%d void count %d", N, iVoid);

	// 4. exact distance and local charts against BFS
	const int R = CvGlobeTopology::CHART_RADIUS;
	std::vector<int> dist;
	long iPairs = 0, iDistBad = 0, iChartChecks = 0, iChartBad = 0, iUnplaced = 0, iFalseAdj = 0, iOffsetBad = 0;
	int iDiameter = 0;
	double fDistTime = 0;
	const int iStep = (iDistSources > 0 && iDistSources < C) ? C / iDistSources : 1;
	for (int s = 0; s < C; s++)
	{
		bfs(g, s, dist);
		// charts for every center
		int iWithin = 0, iPlaced = 0;
		for (int q = 0; q < C; q++)
			if (dist[q] <= R) iWithin++;
		for (int idx = 0; idx < CvGlobeTopology::CHART_SIZE; idx++)
		{
			int dx, dy;
			CvGlobeTopology::chartIndexOffset(idx, dx, dy);
			const int q = g.chartCell(s, dx, dy);
			if (q < 0) continue;
			iPlaced++;
			iChartChecks++;
			if (CvGlobeTopology::hexLength(dx, dy) != dist[q]) iChartBad++;
			int ox, oy;
			if (!g.chartOffset(s, q, ox, oy) || ox != dx || oy != dy) iOffsetBad++;
			for (int d = 0; d < 6; d++)
			{
				const int r = g.chartCell(s, dx + s_aiDX[d], dy + s_aiDY[d]);
				if (r >= 0 && !adjacent(g, q, r)) iFalseAdj++;
			}
		}
		iUnplaced += iWithin - iPlaced;

		if (s % iStep == 0)
		{
			const clock_t t1 = clock();
			for (int q = 0; q < C; q++)
			{
				const int h = g.distance(s, q);
				iPairs++;
				if (h != dist[q]) iDistBad++;
				if (dist[q] > iDiameter) iDiameter = dist[q];
			}
			fDistTime += double(clock() - t1) / CLOCKS_PER_SEC;
		}
	}
	CHECK(iDistBad == 0, "N=%d distance wrong for %ld of %ld pairs", N, iDistBad, iPairs);
	CHECK(iChartBad == 0, "N=%d chart offset length != distance for %ld of %ld", N, iChartBad, iChartChecks);
	CHECK(iUnplaced == 0, "N=%d %ld cells within the chart radius not placed", N, iUnplaced);
	CHECK(iFalseAdj == 0, "N=%d %ld false chart adjacencies", N, iFalseAdj / 2);
	CHECK(iOffsetBad == 0, "N=%d chartOffset disagrees with chartCell %ld times", N, iOffsetBad);

	std::printf("N=%2d cells %5d void %3d diameter %2d | init %.2fs | distance %ld pairs %s (%.0f ns/call) | charts %ld cells %s | hash %08x\n",
		N, C, iVoid, iDiameter, fInit, iPairs, iDistBad ? "WRONG" : "exact", iPairs ? 1e9 * fDistTime / iPairs : 0.0,
		iChartChecks, (iChartBad || iUnplaced || iFalseAdj || iOffsetBad) ? "WRONG" : "exact", g.tableHash());
	if (g_iFailures != iFail0)
		std::printf("  N=%d: %d failures\n", N, g_iFailures - iFail0);
	std::fflush(stdout);
}

int main(int argc, char** argv)
{
	std::vector<int> aiN;
	int iSources = 0;  // 0 = all-pairs distance
	for (int i = 1; i < argc; i++)
	{
		if (argv[i][0] == '-' && argv[i][1] == 's') { iSources = std::atoi(argv[i] + 2); continue; }
		aiN.push_back(std::atoi(argv[i]));
	}
	if (aiN.empty())
	{
		const int aiDefault[] = { 2, 3, 4, 8, 10, 14, 17, 20, 26, 32, 41 };
		aiN.assign(aiDefault, aiDefault + sizeof(aiDefault) / sizeof(aiDefault[0]));
	}
	for (size_t i = 0; i < aiN.size(); i++)
		checkN(aiN[i], iSources);
	std::printf(g_iFailures ? "FAILED (%d)\n" : "all checks pass\n", g_iFailures);
	return g_iFailures ? 1 : 0;
}
