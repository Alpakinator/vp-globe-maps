// See check.sh.
#include <cstring>
#include "stub.h"
#include "CvFractal.h"
CvGlobals GC;

static int same()
{
	unsigned long long calls = 0;
	const int sizes[][2] = { { 80, 52 }, { 105, 70 }, { 128, 80 }, { 40, 24 }, { 180, 94 }, { 33, 61 } };
	for (int seed = 1; seed <= 6; seed++)
		for (int flags = 0; flags < 64; flags++)
			for (int grain = 0; grain <= 7; grain++)
			{
				const int* s = sizes[(seed + flags + grain) % 6];
				const int xe = grain % 3 == 2 ? 6 : 7, ye = grain % 3 == 1 ? 7 : grain % 3 == 2 ? 5 : 6;
				CvRandom r(seed * 1000 + flags);
				CvFractal* f = new CvFractal, *rift = new CvFractal, *hint = new CvFractal;
				rift->fracInit(s[0], s[1], 1 + grain % 3, r, 0, NULL, xe, ye);
				f->fracInit(s[0], s[1], grain, r, flags, (seed & 1) && (flags & 1) ? rift : NULL, xe, ye);
				const int sm = range(min(xe, ye) - grain, 0, min(xe, ye));
				std::vector<byte> h(((1 << (xe - sm)) + (flags & 1 ? 0 : 1)) * ((1 << (ye - sm)) + (flags & 2 ? 0 : 1)));
				for (size_t i = 0; i < h.size(); i++) h[i] = (byte)r.get(256);
				hint->fracInitHinted(s[0], s[1], grain, r, &h[0], (int)h.size(), flags, NULL, xe, ye);
				if (seed <= 2) f->ridgeBuilder(r, 4 + grain * 2, flags & 1, 1, 2);
				unsigned long long sum = 1469598103934665603ull;
				CvFractal* all[3] = { rift, f, hint };
				for (int k = 0; k < 3; k++)
				{
					for (int y = 0; y < s[1]; y++)
						for (int x = 0; x < s[0]; x++) sum = (sum ^ (unsigned)all[k]->getHeight(x, y)) * 1099511628211ull;
					for (int p = 0; p <= 100; p++) sum = (sum ^ (unsigned)all[k]->getHeightFromPercent(p)) * 1099511628211ull;
				}
				printf("seed %d flags %d grain %d size %dx%d: heights %016llx draws %llu %016llx state %016llx\n", seed, flags, grain, s[0], s[1], sum, r.calls, r.hash, r.seed);
				calls += r.calls;
				delete f; delete rift; delete hint;
			}
	printf("%llu random draws\n", calls);
	return 0;
}

struct Stat
{
	double n, sum, sq, land, coast, pairs, polar, polarN;
	Stat() { memset(this, 0, sizeof *this); }
	double sd() const { const double m = sum / n; return std::sqrt(sq / n - m * m); }
};

static void globe()
{
	const int N = 20, W = 80, H = 52, SEEDS = 60;	// 4002 cells against 4160 plots
	CvGlobeTopology t;
	t.init(N);
	printf("                     flat: height sd  land  coast | globe: height sd  land  coast  land beyond 75 degrees\n");
	for (int kind = 0; kind < 3; kind++)
		for (int grain = 1; grain <= 5; grain++)
		{
			Stat a[2];
			for (int g = 0; g < 2; g++)
				for (int seed = 0; seed < SEEDS; seed++)
				{
					GC.map.pGlobe = g ? &t : NULL;
					const int w = g ? t.storageWidth() : W, h = g ? t.storageHeight() : H;
					CvRandom r(seed * 77 + 5);
					CvFractal* f = new CvFractal, *rift = new CvFractal;
					if (kind == 2) rift->fracInit(w, h, 2, r, 0);
					f->fracInit(w, h, grain, r, CvFractal::FRAC_WRAP_X, kind == 2 ? rift : NULL);
					if (kind == 1) f->ridgeBuilder(r, 20, 1, 1, 2);
					const int level = f->getHeightFromPercent(72);
					Stat& s = a[g];
					const int n = g ? t.numCells() : W * H;
					std::vector<int> v(n);
					for (int i = 0; i < n; i++)
					{
						v[i] = g ? f->getHeight(t.storageX(i), t.storageY(i)) : f->getHeight(i % W, i / W);
						s.n++; s.sum += v[i]; s.sq += v[i] * v[i];
						s.land += v[i] >= level;
						if (g && abs(t.latitude(i)) >= 75) { s.polarN++; s.polar += v[i] >= level; }
					}
					for (int i = 0; i < n; i++)
						for (int d = 0; d < 6; d++)
						{
							int o;
							if (g) o = t.neighbor(i, d);
							else
							{
								const int y = i / W, y2 = y + GlobeNet::stepR(d);
								if (y2 < 0 || y2 >= H) continue;
								o = y2 * W + ((i % W - (y >> 1) + GlobeNet::stepQ(d) + (y2 >> 1)) % W + W) % W;
							}
							if (o < 0) continue;
							s.pairs++;
							s.coast += (v[i] >= level) != (v[o] >= level);
						}
					delete f; delete rift;
				}
			printf("%-8s grain %d %15.1f %6.1f%% %6.2f%% | %15.1f %6.1f%% %6.2f%% %8.1f%%\n", kind == 0 ? "plain" : kind == 1 ? "ridges" : "rifts", grain,
				a[0].sd(), 100 * a[0].land / a[0].n, 100 * a[0].coast / a[0].pairs, a[1].sd(), 100 * a[1].land / a[1].n, 100 * a[1].coast / a[1].pairs, 100 * a[1].polar / a[1].polarN);
		}
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "same")) return same();
	globe();
	return 0;
}
