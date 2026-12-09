#include "psx/libgte.h"
#include "psx/gtereg.h"
#include "PsyX/PsyX_globals.h"
#include <cstdio>
#include <cstring>

int g_cfg_pgxpTextureCorrection = 1;
void PsyX_Log_Warning(const char*, ...) {}
extern PGXPVData g_pgxpCache[];
extern ushort g_pgxpVertexIndex;

static bool sameVertex(const PGXPVector3D& a, const PGXPVector3D& b)
{
	return a.px == b.px && a.py == b.py && a.pz == b.pz &&
		a.x.sh == b.x.sh && a.y.sh == b.y.sh && a.z.sh == b.z.sh;
}

int main()
{
	// Include coincident indices, vertices behind the eye and saturation at
	// the screen edge. Cross the reserved 0xffff entry in the PGXP ring.
	constexpr unsigned triangles[] = {0x010200, 0x020103, 0x010201, 0xff0300, 0x0001ff};
	g_pgxpVertexIndex = 65532;
	for (int model = 0; model < 3; ++model)
	{
		gteRegs = {};
		C2_R11 = C2_R22 = C2_R33 = 4096;
		C2_R13 = -128 * model;
		C2_TRZ = model * 1100;
		C2_H = 160 + model;
		C2_OFX = (160 + model) << 16;
		C2_OFY = 128 << 16;
		C2_DQA = -831;
		C2_DQB = 400000;
		PGXP_SetTranslationFraction(.25f, -.5f, .75f);
		PGXP_SetZOffsetScale(.125f * model, 1.f);
		PGXP_BeginIndexedModel();
		for (unsigned indices : triangles)
		{
			for (int reg = 0; reg < 3; ++reg)
			{
				int i = (indices >> (8 * reg)) & 255;
				auto& xy = gteRegs.CP2D.p[2 * reg];
				xy.sw.l = short(i * 113 + model);
				xy.sw.h = short(21000 - i * 150);
				gteRegs.CP2D.p[2 * reg + 1].sw.l = short(i * 77 - 580);
			}
			const auto input = gteRegs;
			const ushort start = g_pgxpVertexIndex;
			GTE_operator(0x0280030);
			const auto expected = gteRegs;
			const PGXPVector3D fifo[] = {g_FP_SXYZ0, g_FP_SXYZ1, g_FP_SXYZ2};
			PGXPVData entries[3];
			for (int i = 0; i < 3; ++i) entries[i] = g_pgxpCache[ushort(start + i)];
			gteRegs = input;
			g_pgxpVertexIndex = start;
			PGXP_RTPTIndexed(indices);
			if (memcmp(&expected, &gteRegs, sizeof(expected)) || g_pgxpVertexIndex != ushort(start + 3) ||
			    !sameVertex(fifo[0], g_FP_SXYZ0) || !sameVertex(fifo[1], g_FP_SXYZ1) || !sameVertex(fifo[2], g_FP_SXYZ2))
			{
				std::fprintf(stderr, "RTPT register mismatch at model %d triangle %06x\n", model, indices);
				return 1;
			}
			for (int i = 0; i < 3; ++i)
				if (memcmp(&entries[i], &g_pgxpCache[ushort(start + i)], sizeof(entries[i])))
					return 1;
		}
	}
}
