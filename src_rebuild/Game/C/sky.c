#include "driver2.h"
#include "sky.h"
#ifdef REDRIVER2_ENHANCED
#include "scenery.h"
#include "world_quad.h"
#include "sky_reflection.h"
#include <math.h>
#endif
#include "system.h"
#include "mission.h"
#include "models.h"
#include "draw.h"
#include "camera.h"
#include "main.h"
#include "debris.h"
#include "players.h"

struct RGB16
{
	short r, g, b, pad;
};

struct FLAREREC
{
	RGB16 transparency;
	char size;
	short gapmod;
};

int sky_y_offset[4] = { -17, -17, -17, -17 };

unsigned char HorizonLookup[4][4] = {
	{0, 0, 20, 20},
	{20, 20, 0, 0},
	{0, 0, 20, 20},
	{0, 0, 20, 20},
};

unsigned char HorizonTextures[40] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
	0, 1, 2, 3, 4, 5, 6, 7,
	20, 21, 22, 23, 24, 25, 26, 27,
	16, 17, 18, 19
};


SVECTOR sun_position[4] = {
	{-32000,-11000,-5000},
	{-32000,-11000,-5000},
	{-32000,-11000,-5000},
	{-32000,-11000,-5000}
};

SVECTOR moon_position[4] = {
	{-32000,-11500,-18000},
	{-32000,-11500,-18000,},
	{-32000,-11500,-18000,},
	{-32000,-11500,-18000,}
};

SVECTOR moon_shadow_position[4] =
{
	{ 33536, 54036, 47536, 0 },
	{ 33536, 54036, 47536, 0 },
	{ 33536, 54036, 47536, 0 },
	{ 33536, 10500, 47536, 0 }
};

FLAREREC flare_info[8] =
{
	{
		{0,0,90},16, 48
	},
	{
		{80,40,4},48,72
	},
	{
		{90,0,0},48,96
	},
	{
		{0,90,0},16,144
	},
	{
		{0,0,90},64,160
	},
	{
		{90,90,0},32,184
	},
	{
		{90,0,0},32,208
	},
	{
		{0,0,90},48,15
	}
};

int tunnelDir[3][2] =
{
	{2000, 3064},
	{2048, 0},
	{2048, 4095}
};

VECTOR tunnelPos[3][2] =
{
	{
		{ -398650, 0, -161000, 0 },
		{ -340300, 2000, -103000, 0 }
	},
	{
		{ 272800, 0, 41200, 0 },
		{ 271963, 2000, 168187, 0 }
	},

	{
		{ -115100, 0, -193200, 0 },
		{ -113300, -400, -132501, 0 }
	}
};

UV skytexuv[28] = { 0 };
short skyclut[28];
short skytpage[28];

static bool driver1Sky;

static void SetDriver1SkyTiles()
{
	// The PS1 panorama repeats a 4 x 3 tile grid in every quadrant. The
	// donor dome winds its four upper faces in reverse order and rotates two.
	for (int face = 0; face < 20; ++face)
	{
		const int band = face / 4;
		const int row = band < 3 ? band : 5 - band;
		const int col = band == 0 ? (4 - face) % 4 : (face + 1) % 4;
		const u_char left = (col % 2) * 128, right = left + 127;
		const u_char top = row * 84 + (band >= 3 ? 83 : 0);
		const u_char bottom = row * 84 + (band >= 3 ? 0 : 83);
		UV uv = {left, top, right, top, left, bottom, right, bottom};
		if (band == 0 && (face & 1))
			uv = {left, bottom, left, top, right, bottom, right, top};
		skytexuv[face] = uv;
		skytpage[face] = GetTPage(0, 0, 320 + (col / 2) * 64, 0);
		skyclut[face] = GetClut(320 + col * 16, 252 + row);
	}
}

static int HorizonTexture(int offset, int face)
{
	return driver1Sky ? face : HorizonTextures[offset + face];
}

// [D] [T]
#ifdef REDRIVER2_ENHANCED
static unsigned short questSkyZenith;
static float horizonAir[8][3];
static SVECTOR twilightSun;
static void SampleQuestHorizon(const unsigned short* words);
#endif
void LoadSky(void)
{
	char name[48];

	int skyNum;
	RECT16 rect;
	
	int offset;

	int flipped;
	int single;

	int u,v,x,y,ry;
	int tp_x, clut_x, i;

	i = 0;
	y = 0;
	offset = 0;
	flipped = 1;

	do {
		if (flipped) 
		{
			switch(y)
			{
				default:
					ry = 0;
					flipped = 0;
					single = 1;
					break;
				case 1:
					ry = 0;
					flipped = 0;
					single = 0;
					break;
				case 2:
					ry = 1;
					flipped = 0;
					single = 0;
					break;
				case 3:
					ry = 1;
					flipped = 1;
					single = 0;
					break;
				case 4:
					ry = 0;
					flipped = 1;
					single = 0;
					break;
				case 5:
					ry = 2;
					flipped = 0;
					single = 0;
					break;
				case 6:
					ry = 2;
					flipped = 1;
					single = 0;
					break;
			}
		}
		else
		{
			ry = 0;
			flipped = 0;
			single = 1;
		}

		x = 0;
		y++;

		clut_x = 320;
		tp_x = 320;

		v = ry * 84;

		do {
			u = x * 128;
		
			if (single)
			{
				skytexuv[i].u0 = u;
				skytexuv[i].v0 = v;
				skytexuv[i].u1 = u;
				skytexuv[i].v1 = v;
				skytexuv[i].u2 = u;
				skytexuv[i].v2 = v;
				skytexuv[i].u3 = u;
				skytexuv[i].v3 = v;
			}
			else if (flipped) 
			{
				skytexuv[i].u0 = u;
				skytexuv[i].v0 = v + 83;
				skytexuv[i].u1 = u + 127;
				skytexuv[i].v1 = v + 83;
				skytexuv[i].u2 = u;
				skytexuv[i].v2 = v;
				skytexuv[i].u3 = u + 127;
				skytexuv[i].v3 = v;
			}
			else
			{
				skytexuv[i].u0 = u;
				skytexuv[i].v0 = v;
				skytexuv[i].u1 = u + 127;
				skytexuv[i].v1 = v;
				skytexuv[i].u2 = u;
				skytexuv[i].v2 = v + 83;
				skytexuv[i].u3 = u + 127;
				skytexuv[i].v3 = v + 83;
			}
	
			skytpage[i] = GetTPage(0,0,tp_x & ~0x3f, ry * 84 & 768);
			skyclut[i] = GetClut(clut_x,ry + 252);

			tp_x += 32;
			clut_x += 16;

			x++;
			i++;
		} while (x < 4);
	
		flipped = (y < 7);
		
	} while (y < 7);

	if (GameLevel == 1)
		skyNum = 1;
	else if (GameLevel == 2)
		skyNum = 2;
	else if (GameLevel == 3)
		skyNum = 3;
	else
		skyNum = 0;

	if (gWeather - 1U < 2)
	{
		if (gTimeOfDay == TIME_NIGHT)
			offset = 0x10000;
		else
			offset = 0x20000;
	}
	else
	{
		if (gTimeOfDay == TIME_DAWN)
			offset = 0x30000;
		else if (gTimeOfDay == TIME_DAY)
			offset = 0;
		else if (gTimeOfDay == TIME_DUSK)
			offset = 0x40000;
		else if (gTimeOfDay == TIME_NIGHT)
			offset = 0x10000;
	}

	driver1Sky = false;
	if (IsDriver1City(GameLevel))
	{
		// LA has separate clear and rainy night panoramas on the disc.
		const bool wetSky = (gWeather == WEATHER_RAIN || gWeather == WEATHER_WET) &&
			(GameLevel == CITY_LA || gTimeOfDay != TIME_NIGHT);
		const int set = wetSky ? 2 : gTimeOfDay == TIME_NIGHT ? 1 : 0;
		sprintf(name, "D1PACK1\\%s.RAW", LevelNames[GameLevel]);
		if (GameLevel == CITY_MIAMI && !FileExists(name)) strcpy(name, "DATA\\SKY4.RAW");
		driver1Sky = FileExists(name) && LoadfileSeg(name, (char*)_primTab1, set * 0x10000, 0x10000) == 0x10000;
	}
	if (driver1Sky)
		SetDriver1SkyTiles();
	else
	{
		sprintf(name, "DATA\\SKY%d.RAW", skyNum);
		LoadfileSeg(name, (char*)_primTab1, offset, 0x10000);
	}

#ifdef REDRIVER2_ENHANCED
	// The top face of the panorama uses the first texel of the first 4-bit tile.
	const auto* skyWords = (const unsigned short*)_primTab1;
	questSkyZenith = skyWords[252 * 128 + (skyWords[0] & 15)];
	SampleQuestHorizon(skyWords);
#endif
	setRECT(&rect, 320, 0, 128, 256);

	LoadImage(&rect, (u_long*)_primTab1);

	DrawSync(0);
}

// [D] [T]
#if USE_PGXP
void DisplaySun(DVECTORF* pos, CVECTOR* col, int flare_col)
#else
void DisplaySun(DVECTOR* pos, CVECTOR* col, int flare_col)
#endif
{
	short sn, cs;
	int sz;

	POLY_FT4* polys;
	POLY_FT3* null;

	int u0, u1, v0, v2;
	short width, height;

	u0 = sun_texture.coords.u0;
	u1 = sun_texture.coords.u1;
	v0 = sun_texture.coords.v0;
	v2 = sun_texture.coords.v2;

	null = (POLY_FT3*)current->primptr;
	setPolyFT3(null);

	null->x0 = -1;
	null->y0 = -1;
	null->x1 = -1;
	null->y1 = -1;
	null->x2 = -1;
	null->y2 = -1;
	null->tpage = 0;

	addPrim(current->ot + 0x1079, null);
	current->primptr += sizeof(POLY_FT3);

	polys = (POLY_FT4*)current->primptr;
	setPolyFT4(polys);
	setSemiTrans(polys, 1);

	polys->r0 = col->r;
	polys->g0 = col->g;
	polys->b0 = col->b;

	width = (((u1 - (u0 - 1)) / 2) * 3) / 4;
	height = (((v2 - (v0 - 1)) / 2) * 3) / 4;

	polys->x0 = pos->vx - width;
	polys->y0 = pos->vy - height;
	polys->x1 = pos->vx + width;
	polys->y1 = pos->vy - height;
	polys->x2 = pos->vx - width;
	polys->y2 = pos->vy + height;
	polys->x3 = pos->vx + width;
	polys->y3 = pos->vy + height;

	polys->u0 = sun_texture.coords.u0;
	polys->v0 = sun_texture.coords.v0;
	polys->u1 = sun_texture.coords.u1;
	polys->v1 = sun_texture.coords.v1;
	polys->u2 = sun_texture.coords.u2;
	polys->v2 = sun_texture.coords.v2;
	polys->u3 = sun_texture.coords.u3;
	polys->v3 = sun_texture.coords.v3;
	polys->clut = sun_texture.clutid;
	polys->tpage = sun_texture.tpageid | 0x20;

	addPrim(current->ot + 0x1079, polys);
	current->primptr += sizeof(POLY_FT4);

	cs = RCOS(camera_angle.vy);  //rcossin_tbl[(camera_angle.vy & 0x1ffe) + 1];
	sn = RSIN(camera_angle.vy);  //rcossin_tbl[camera_angle.vy & 0x1ffe];

	sz = -(((flare_texture.coords.u1 - (flare_texture.coords.u0 - 1)) / 2) * 3) / 4;

	polys = (POLY_FT4*)current->primptr;
	setPolyFT4(polys);
	setSemiTrans(polys, 1);

	polys->r0 = (flare_col / 2);
	polys->g0 = (flare_col / 2);
	polys->b0 = (flare_col / 2);

	width = (cs - sn) * sz >> 0xc;
	height = (sn + cs) * sz >> 0xc;

	polys->x0 = pos->vx + width;
	polys->y0 = pos->vy + height;
	polys->x1 = pos->vx - height;
	polys->y1 = pos->vy + width;
	polys->x2 = pos->vx + height;
	polys->y2 = pos->vy - width;
	polys->x3 = pos->vx - width;
	polys->y3 = pos->vy - height;
	polys->u0 = flare_texture.coords.u0;
	polys->v0 = flare_texture.coords.v0;
	polys->u1 = flare_texture.coords.u1;
	polys->v1 = flare_texture.coords.v1;
	polys->u2 = flare_texture.coords.u2;
	polys->v2 = flare_texture.coords.v2;
	polys->u3 = flare_texture.coords.u3;
	polys->v3 = flare_texture.coords.v3;
	polys->clut = flare_texture.clutid;
	polys->tpage = flare_texture.tpageid | 0x20;

	addPrim(current->ot + 0x1078, polys);
	current->primptr += sizeof(POLY_FT4);
}

// [D] [T]
#if USE_PGXP
void DisplayMoon(DVECTORF* pos, CVECTOR* col, int flip)
#else
void DisplayMoon(DVECTOR* pos, CVECTOR* col, int flip)
#endif
{
	short width;
	short height;
	
	POLY_FT3* null;
	POLY_FT4* polys;
	
	null = (POLY_FT3*)current->primptr;
	setPolyFT3(null);

	null->x0 = -1;
	null->y0 = -1;
	null->x1 = -1;
	null->y1 = -1;
	null->x2 = -1;
	null->y2 = -1;
	null->tpage = 0;

	addPrim(current->ot + 0x1079, null);

	current->primptr += sizeof(POLY_FT3);

	polys = (POLY_FT4*)current->primptr;

	setPolyFT4(polys);
	setSemiTrans(polys, 1);

	polys->r0 = col->r;
	polys->g0 = col->g;
	polys->b0 = col->b;

	width = (moon_texture.coords.u1 - (moon_texture.coords.u0 - 1)) / 2;
	height = (moon_texture.coords.v2 - (moon_texture.coords.v0 - 1)) / 2;

	if (flip != 0)
		height = -height;

	polys->x0 = pos->vx - width;
	polys->y0 = pos->vy - height;
	polys->x1 = pos->vx + width;
	polys->y1 = pos->vy - height;
	polys->x2 = pos->vx - width;
	polys->y2 = pos->vy + height;
	polys->x3 = pos->vx + width;
	polys->y3 = pos->vy + height;

	polys->u0 = moon_texture.coords.u0;
	polys->v0 = moon_texture.coords.v0;
	polys->u1 = moon_texture.coords.u1;
	polys->v1 = moon_texture.coords.v1;
	polys->u2 = moon_texture.coords.u2;
	polys->v2 = moon_texture.coords.v2;
	polys->u3 = moon_texture.coords.u3;
	polys->v3 = moon_texture.coords.v3;

	polys->clut = moon_texture.clutid;
	polys->tpage = moon_texture.tpageid | 0x20;

	addPrim(current->ot + 0x1079, polys);
	current->primptr += sizeof(POLY_FT4);
}

extern VECTOR dummy;
RECT16 sun_source = {
		1008,
		456,
		16,
		10
};

// [D] [T]
void DrawLensFlare(void)
{
	static char last_attempt_failed; // offset 0x0
	static ushort buffer[16*10];

	RECT16 viewp = { -1,-1,321,257 };

	int flarez;
	int distance_to_sun;
	int bufferY;
	int bufferX;
	POLY_FT4 *poly;
	FLAREREC *pFlareInfo;
	int shade;
	ushort *pwBuffer;
	DR_MOVE* sample_sun;
	int ygap;
	int xgap;
	int flare_col;
	int flaresize;
	
	int haze_col;

#if USE_PGXP
	DVECTORF sun_pers_conv_position;
#else
	DVECTOR sun_pers_conv_position;
#endif
	
	RECT16 source;
	CVECTOR col;

	source = sun_source;

	if (gWeather - 1U <= 1 || (M_BIT(gTimeOfDay) & (M_BIT(TIME_DAWN) | M_BIT(TIME_DUSK))))
		return;
	
	if (gTimeOfDay == TIME_NIGHT)
		col.r = 128;
	else
		col.r = 254;

	flare_col = 0;

	col.g = col.r;
	col.b = col.r;

	// get the sun brightness from framebuffer copy
	if (gTimeOfDay != TIME_NIGHT && last_attempt_failed == 0)
	{
		pwBuffer = buffer;
		StoreImage(&source, (u_long*)buffer);

		bufferY = 0;
		do
		{
			bufferY++;
			bufferX = 0;

			do
			{
				if (*pwBuffer == 0xFFFF || *pwBuffer == 0x7fff)
					flare_col++;

				bufferX++;
				pwBuffer++;
			}
			while (bufferX < 12);

			pwBuffer += 4;
		}
		while (bufferY < 10);
	}

	gte_SetRotMatrix(&inv_camera_matrix);
	gte_SetTransVector(&dummy);

	if (gTimeOfDay == TIME_NIGHT)
	{
		gte_ldv0(&moon_position[CityAssetSet(GameLevel)]);
	}
	else
	{
		gte_ldv0(&sun_position[CityAssetSet(GameLevel)]);
	}

	gte_rtps();

	gte_stsxy(&sun_pers_conv_position);

	gte_stszotz(&flarez);
	
	xgap = sun_pers_conv_position.vx - 160;
	ygap = sun_pers_conv_position.vy - 128;

	//sun_pers_conv_position.vy = (short)((u_int)sun_pers_conv_position >> 0x10);
	
	distance_to_sun = SquareRoot0(xgap * xgap + ygap * ygap);

	if (gTimeOfDay == TIME_NIGHT)
	{
		if (distance_to_sun < 500)
		{
			DisplayMoon(&sun_pers_conv_position, &col, 0);
			col.r = 64;
			col.b = 64;
			col.g = 64;
			
			gte_ldv0(&moon_shadow_position[CityAssetSet(GameLevel)]);
			gte_rtps();
			gte_stsxy(&sun_pers_conv_position);

			DisplayMoon(&sun_pers_conv_position, &col, 1);
		}
	}
	else
	{
		if (flarez > 0 && distance_to_sun < 500)
		{
			DisplaySun(&sun_pers_conv_position, &col, flare_col);
			
			haze_col = (60 - (distance_to_sun / 2)) * flare_col;
			
			add_haze((haze_col / 6 + (haze_col >> 0x1f) >> 3) - (haze_col >> 0x1f), haze_col >> 6, 7);
			shade = flare_col / 3 - (distance_to_sun * 80) / 500;
	
			if (shade > -1 && flare_col != 0)
			{
				pFlareInfo = flare_info;
				
				do
				{
					int xpos, ypos, gapmod;
					
					gapmod = (128 - pFlareInfo->gapmod) * 2;
					flaresize = (pFlareInfo->size / 2);
					
					xpos = (xgap * gapmod) / 256;
					ypos = (ygap * gapmod) / 256;

					poly = (POLY_FT4*)current->primptr;
					setPolyFT4(poly);
					setSemiTrans(poly, 1);

					poly->x0 = poly->x2 = (xpos + 160) - flaresize;
					poly->y0 = poly->y1 = (ypos + 128) - flaresize;

					poly->x1 = poly->x3 = poly->x0 + pFlareInfo->size;
					poly->y2 = poly->y3 = poly->y0 + pFlareInfo->size;

					poly->r0 = (pFlareInfo->transparency.r * shade >> 6);
					poly->g0 = (pFlareInfo->transparency.g * shade >> 6);
					poly->b0 = (pFlareInfo->transparency.b * shade >> 6);
					
					poly->u0 = lensflare_texture.coords.u0;
					poly->v0 = lensflare_texture.coords.v0;
					poly->u1 = lensflare_texture.coords.u1;
					poly->v1 = lensflare_texture.coords.v1;
					poly->u2 = lensflare_texture.coords.u2;
					poly->v2 = lensflare_texture.coords.v2 - 4;
					poly->u3 = lensflare_texture.coords.u3;
					poly->v3 = lensflare_texture.coords.v3 - 4;
					
					poly->clut = lensflare_texture.clutid;
					poly->tpage = lensflare_texture.tpageid | 0x20;

					addPrim(current->ot + 10, poly);
					current->primptr += sizeof(POLY_FT4);

					pFlareInfo++;
				}
				while (pFlareInfo < flare_info + 8);
			}
		}

#if USE_PGXP
		// remap
		PsyX_GetPSXWidescreenMappedViewport(&viewp);
		sun_pers_conv_position.vx = RemapVal(sun_pers_conv_position.vx, float(viewp.x), float(viewp.w), 0.0f, 320.0f);
#endif
		
		sun_pers_conv_position.vx = sun_pers_conv_position.vx - 8;
		sun_pers_conv_position.vy = sun_pers_conv_position.vy - 4;
		
		// store framebuffer image of sun separately in VRAM
		if (sun_pers_conv_position.vx > -1 &&
			sun_pers_conv_position.vy > -1 &&
			sun_pers_conv_position.vx + 16 < 321 &&
			sun_pers_conv_position.vy + 10 < 257)
		{
			last_attempt_failed = 0;

			source.x = sun_pers_conv_position.vx;
			source.y = sun_pers_conv_position.vy + last->disp.disp.y;

			sample_sun = (DR_MOVE*)current->primptr;
			SetDrawMove(sample_sun, &source, 1008, 456);

			addPrim(current->ot + 0x20, sample_sun);
			current->primptr += sizeof(DR_MOVE);
		}
		else
		{
			last_attempt_failed = 1;
		}
	}
}

int gTunnelNum = -1;
int skyFade;

// [D] [T]
void TunnelSkyFade(void)
{
	int dX, dZ, diffZ, diffX;
	int len, l2;
	VECTOR* v2;
	VECTOR* v1;
	int tun;
	int px, pz;

	if (GameLevel != 3 && gTunnelNum < 3)
		tun = gTunnelNum;
	else
		tun = 2;

	v1 = NULL;
	v2 = NULL;

	// HMM?
	// DIFF_ANGLES(camera_angle.vy, tunnelDir[tun][0]) + 1247 < 2495;

	if (DIFF_ANGLES(camera_angle.vy, tunnelDir[tun][0]) + 1247 < 2495) // (((tunnelDir[tun][0] - camera_angle.vy) + 2048 & 4095) - 801 < 2495)
		v1 = &tunnelPos[tun][0];

	if (DIFF_ANGLES(camera_angle.vy, tunnelDir[tun][1]) + 1247 < 2495) // (((tunnelDir[tun][1] - camera_angle.vy) + 2048 & 4095) - 801 < 2495)
		v2 = &tunnelPos[tun][1];

	px = MainPlayer.pos[0];
	pz = MainPlayer.pos[2];

	if(v1 && v2)
	{
		dX = (v1->vx - px) >> 5;		// [A] smooth sky fade
		dZ = (v1->vz - pz) >> 5;

		diffX = (v2->vx - px) >> 5;
		diffZ = (v2->vz - pz) >> 5;

		len = (dX * dX + dZ * dZ);
		l2 = (diffX * diffX + diffZ * diffZ);

		if (l2 <= len)
			len = l2;
	}
	else if(v2)
	{
		diffX = (v2->vx - px) >> 5;
		diffZ = (v2->vz - pz) >> 5;

		len = (diffX * diffX + diffZ * diffZ);
	}
	else if(v1)
	{
		diffX = (v1->vx - px) >> 5;
		diffZ = (v1->vz - pz) >> 5;

		len = (diffX * diffX + diffZ * diffZ);
	}
	else
	{
		skyFade = 0;
		return;
	}

	// [A] smooth sky fade
	len >>= 12;

	if (len <= 128)
		skyFade = -len + 128;
	else
		skyFade = 0;
}

// [D] [T]
void calc_sky_brightness(RGB16* skycolor)
{
	int dawn;
	dawn = DawnCount >> 5;

	if(M_BIT(gTimeOfDay) & (M_BIT(TIME_DAWN) | M_BIT(TIME_DUSK)))
	{
		if (gTimeOfDay == TIME_DAWN)
		{
			skycolor->r = dawn + 41;
			skycolor->b = dawn + 28;
		}
		else if (gTimeOfDay == TIME_DUSK)
		{
			skycolor->r = 143 - dawn;
			skycolor->b = 128 - dawn;
		}

		if (skycolor->r < 26)
			skycolor->r = 26;
		else if (skycolor->r > 128)
			skycolor->r = 128;

		if (skycolor->b < 26)
			skycolor->b = 26;
		else if (skycolor->b > 128)
			skycolor->b = 128;

		skycolor->g = skycolor->b;
	}
	else
	{
		skycolor->b = 128;
		skycolor->g = 128;
		skycolor->r = 128;
	}
	
	if (gTunnelNum == -1 || 
		GameLevel == 0 ||
		GameLevel == 1 && gTunnelNum == 2 ||
		GameLevel == 2 ||
		GameLevel == 3 && gTunnelNum != 1)
		return;

	TunnelSkyFade();

	if (skycolor->r > skyFade)
		skycolor->r = skyFade;

	if (skycolor->g > skyFade)
		skycolor->g = skyFade;

	if (skycolor->b > skyFade)
		skycolor->b = skyFade;
}

#if USE_PGXP
DVECTORF scratchPad_skyVertices[35];	// 1f800044
#else
#define scratchPad_skyVertices ((DVECTOR*)getScratchAddr(0x11))	// 1f800044
static_assert(0x11 + sizeof(DVECTOR) * 35 < 1024 - sizeof(_pct), "scratchpad overflow");
#endif

// [D] [T]
void PlotSkyPoly(POLYFT4* polys, int skytexnum, unsigned char r, unsigned char g, unsigned char b)
{
	POLYFT4* src;
	POLY_FT4* poly;

	src = polys;
	poly = (POLY_FT4*)current->primptr;

#if USE_PGXP
	DVECTORF* outpoints = scratchPad_skyVertices;
#else
	DVECTOR* outpoints = scratchPad_skyVertices;
#endif

	{
		setPolyFT4(poly);

		poly->r0 = r;
		poly->g0 = g;
		poly->b0 = b;

		*(u_int*)&poly->x0 = *(u_int*)&outpoints[src->v0].vx;
		*(u_int*)&poly->x1 = *(u_int*)&outpoints[src->v1].vx;
		*(u_int*)&poly->x2 = *(u_int*)&outpoints[src->v3].vx;
		*(u_int*)&poly->x3 = *(u_int*)&outpoints[src->v2].vx;
	
		*(ushort*)&poly->u0 = *(ushort*)&skytexuv[skytexnum].u2;
		*(ushort*)&poly->u1 = *(ushort*)&skytexuv[skytexnum].u3;
		*(ushort*)&poly->u2 = *(ushort*)&skytexuv[skytexnum].u0;
		*(ushort*)&poly->u3 = *(ushort*)&skytexuv[skytexnum].u1;
		
		poly->clut = skyclut[skytexnum];
		poly->tpage = skytpage[skytexnum];

		addPrim(current->ot + OTSIZE - 1, poly);

#if USE_PGXP && USE_EXTENDED_PRIM_POINTERS
		poly->pgxp_index = outpoints[src->v0].pgxp_index;
#endif 

		current->primptr += sizeof(POLY_FT4);
	}
}

#ifdef REDRIVER2_ENHANCED
static int QuestHorizonScale()
{
	return QuestHasCity() ? 400 : 256;
}
#endif

template<class Emit>
static void PlotHorizonFaces(MODEL* model, int textureOffset, const RGB16& color, Emit emit)
{
	unsigned char* data = GET_MODEL_DATA(unsigned char, model, poly_block);
	const int stride = PolySizes[*data];
	for (int i = 0; i < model->num_polys; ++i, data += stride)
	{
		// The final eight quads are the reflection below the skyline.
		const int shift = i >= model->num_polys - 8;
		emit((POLYFT4*)data, HorizonTexture(textureOffset, i),
			 color.r >> shift, color.g >> shift, color.b >> shift, shift != 0);
	}
}

// [D] [T]
void PlotHorizonMDL(MODEL* model, int horizontaboffset, RGB16* skycolor)
{
	SVECTOR* verts;

#if USE_PGXP
	DVECTORF* dv;
#else
	DVECTOR* dv;
#endif

	int count;
	int z;

	z = -1;
	verts = GET_MODEL_DATA(SVECTOR, model, vertices);
	dv = scratchPad_skyVertices;
	count = model->num_vertices;

#if USE_PGXP
#ifdef REDRIVER2_ENHANCED
	PGXP_SetZOffsetScale(0.0f, QuestHorizonScale());
#else
	PGXP_SetZOffsetScale(0.0f, 256.0f);
#endif
#endif

	do
	{
		gte_ldv3(verts, verts+1, verts+2);
		gte_rtpt();
		gte_stsxy3(dv, dv+1, dv+2);

		if(count == 15)
			gte_stszotz(&z);

#if USE_PGXP
		// store PGXP index
		// HACK: -1 is needed here for some reason
		dv[0].pgxp_index = dv[1].pgxp_index = dv[2].pgxp_index = PGXP_GetIndex(0) - 1;
#endif
		dv += 3;
		verts += 3;
		count -= 3;
	} while (count);

#if USE_PGXP
	PGXP_SetZOffsetScale(0.0f, 1.0f);
#endif

	if (z > 0)
		PlotHorizonFaces(model, horizontaboffset, *skycolor,
			[](POLYFT4* face, int texture, int r, int g, int b, bool) { PlotSkyPoly(face, texture, r, g, b); });
}

#ifdef REDRIVER2_ENHANCED
// Intersect a sky ray with the same triangles and UVs drawn by DrawQuestSkyDome.
// Sampling the air a few degrees above the rooftops avoids baking towers into the fog.
static int HorizonTexel(const unsigned short* words, float dx, float dz, float rise)
{
    const int quadrants[] = {0, 2, 3, 1};
    for (int side = 0; side < 4; ++side) {
        MODEL* m = modelpointers[quadrants[side]];
        if (!m || m == &dummyModel || m->num_polys <= 8) continue;
        const auto* verts = GET_MODEL_DATA(SVECTOR, m, vertices);
        auto* data = GET_MODEL_DATA(unsigned char, m, poly_block);
        const int stride = PolySizes[*data];
        for (int i = 0; i < m->num_polys - 8; ++i, data += stride) {
            const auto& f = *(POLYFT4*)data;
            const int tex = HorizonTexture(HorizonLookup[CityAssetSet(GameLevel)][side], i);
            const auto& uv = skytexuv[tex];
            const int ids[] = {f.v0, f.v1, f.v2, f.v3};
            const float u[] = {float(uv.u2),float(uv.u3),float(uv.u1),float(uv.u0)};
            const float v[] = {float(uv.v2),float(uv.v3),float(uv.v1),float(uv.v0)};
            float x[4], y[4], along[4];
            for (int j = 0; j < 4; ++j) {
                const auto& p = verts[ids[j]];
                along[j] = dx*p.vx + dz*p.vz;
                x[j] = dz*p.vx - dx*p.vz;
                y[j] = p.vy + sky_y_offset[CityAssetSet(GameLevel)] + rise*along[j];
            }
            for (int b = 1; b <= 2; ++b) {
                const int c = b+1;
                const float det = (x[b]-x[0])*(y[c]-y[0]) - (y[b]-y[0])*(x[c]-x[0]);
                if (fabsf(det) < .001f) continue;
                const float wb = (y[0]*x[c] - x[0]*y[c])/det;
                const float wc = (x[0]*y[b] - y[0]*x[b])/det, wa = 1-wb-wc;
                if (wa < -.0001f || wb < -.0001f || wc < -.0001f ||
                    wa*along[0]+wb*along[b]+wc*along[c] <= 0) continue;
                const int pageX = ((skytpage[tex] & 15)*64 - 320)*4;
                const int tx = pageX + int(lroundf(wa*u[0]+wb*u[b]+wc*u[c]));
                const int ty = int(lroundf(wa*v[0]+wb*v[b]+wc*v[c]));
                if (unsigned(tx) >= 512 || unsigned(ty) >= 252) continue;
                const int palette = (252 + ty/84)*128 + (tx/128)*16;
                return words[palette + ((words[ty*128 + tx/4] >> ((tx & 3)*4)) & 15)];
            }
        }
    }
    return questSkyZenith;
}

static void SampleQuestHorizon(const unsigned short* words)
{
    SkyReflection::Pixels reflection;
    for (int x = 0; x < SkyReflection::width; ++x) {
        const float azimuth = (x + .5f) * (6.2831853f / SkyReflection::width);
        const float dx = cosf(azimuth), dz = sinf(azimuth);
        for (int y = 0; y < SkyReflection::height; ++y) {
            const float up = (y + .5f) / SkyReflection::height;
            const int pixel = HorizonTexel(words, dx, dz, up / sqrtf(1.f - up * up));
            auto& rgb = reflection[y * SkyReflection::width + x];
            for (int channel = 0; channel < 3; ++channel)
                rgb[channel] = ((pixel >> (5 * channel)) & 31) * 255 / 31;
        }
    }
    SkyReflection::update(reflection);
    float best = -1.f;
    for (int i = 0; i < 8; ++i) {
        auto& air = horizonAir[i];
        air[0] = air[1] = air[2] = 0;
        for (int offset = -1; offset <= 1; ++offset) {
            const float a = i*.78539816f + offset*.16f;
            for (float rise : {.055f, .11f, .18f}) {
                const int pixel = HorizonTexel(words, cosf(a), sinf(a), rise);
                for (int ch = 0; ch < 3; ++ch)
                    air[ch] += ((pixel >> (5*ch)) & 31) / (31.f*9.f);
            }
        }
        // The disc repeats some sky sectors. Break equal-colour ties towards
        // the authored sun, and keep this direction for the whole ride.
        const float a = i*.78539816f;
        const float score = .65f*air[0] + .32f*air[1] - .16f*air[2] - .014f*cosf(a);
        if (score > best) {
            best = score;
            twilightSun = {short(30000*cosf(a)), -9400, short(30000*sinf(a))};
        }
    }
}

void QuestHorizonAir(float (*out)[4])
{
    RGB16 light = {128,128,128};
    calc_sky_brightness(&light);
    out[5][3] = light.r / 128.f;
    out[6][3] = light.g / 128.f;
    out[7][3] = light.b / 128.f;
    for (int i = 0; i < 8; ++i) {
        out[i][0] = horizonAir[i][0] * light.r/128.f;
        out[i][1] = horizonAir[i][1] * light.g/128.f;
        out[i][2] = horizonAir[i][2] * light.b/128.f;
    }
}

const SVECTOR& QuestSunDirection()
{
    // Keep the original azimuth and put the tropical midday sun higher.
    static const SVECTOR miami = {-28370, -16750, -6030};  // Driver 1 Miami, 30 degrees
    static const SVECTOR havana = {-18200, -27300, -2844}; // 56 degrees
    static const SVECTOR rio = {-15400, -28900, -2406};    // 62 degrees
    if (gTimeOfDay == TIME_DAY) {
        if (GameLevel == CITY_MIAMI) return miami;
        if (GameLevel == 1 || IsDriver1City(GameLevel)) return havana;
        if (GameLevel == 3) return rio;
    }
    if ((gTimeOfDay == TIME_DUSK || gTimeOfDay == TIME_DAWN) && twilightSun.vy) return twilightSun;
    return sun_position[CityAssetSet(GameLevel)];
}

bool QuestHasDaySun()
{
	return GameLevel != CITY_GARAGE && gTimeOfDay == TIME_DAY && gWeather != WEATHER_RAIN && gWeather != WEATHER_WET && gWeather != WEATHER_SNOW;
}

float QuestSunStrength()
{
    if (GameLevel == CITY_GARAGE) return 0.f;
    if (QuestHasDaySun()) return 1.f;
    if (gWeather == WEATHER_RAIN || gWeather == WEATHER_WET || gWeather == WEATHER_SNOW || gTimeOfDay == TIME_NIGHT) return 0.f;
    return .55f;
}

static QuestEyePoint QuestSkyToEye(float x, float y, float z)
{
	auto axis = [&](int row) {
		const auto& m = inv_camera_matrix.m[row];
		return (m[0]*x + m[1]*y + m[2]*z) / ONE;
	};
	return {axis(0), axis(1), axis(2)};
}

static void DrawQuestSun()
{
	const auto& sun = QuestSunDirection();
	const float x = sun.vx, y = sun.vy, z = sun.vz;
	const float horizontal = sqrtf(x*x + z*z);
	const float length = sqrtf(horizontal*horizontal + y*y);
	const QuestEyePoint right = {z / horizontal, 0.f, -x / horizontal};
	const QuestEyePoint down = {-y*x / (length*horizontal), horizontal / length, -y*z / (length*horizontal)};
	auto corner = [&](float u, float v) {
		return QuestSkyToEye(x + u*right.x + v*down.x, y + v*down.y, z + u*right.z + v*down.z);
	};
	// Both sprites cover a fixed angle and share the original level's sun direction.
	// Submit them first in the sky bucket so the panorama is drawn beneath them.
	auto sprite = [&](const TEXTURE_DETAILS& texture, float angularRadius, RGB16 tint) {
		const float r = length * angularRadius;
		auto& quad = QuestAddWorldQuad(current->ot + OTSIZE - 1);
		setcode(&quad, questBlendedQuadCode);
		quad.tag.pgxp_index = &texture == &sun_texture ? questSunMarker : questSkyMarker;
		quad.points[0] = corner(-r, -r);
		quad.points[1] = corner(r, -r);
		quad.points[2] = corner(r, r);
		quad.points[3] = corner(-r, r);
		const auto& t = texture.coords;
		const unsigned char uv[4][2] = {{t.u0,t.v0}, {t.u1,t.v1}, {t.u3,t.v3}, {t.u2,t.v2}};
		memcpy(quad.uv, uv, sizeof(uv));
		quad.tag.pad0 = tint.r;
		quad.tag.pad1 = tint.g;
		quad.tag.pad2 = tint.b;
		quad.clut = texture.clutid;
		quad.tpage = texture.tpageid | 0x20;
	};
	sprite(sun_texture, .031f, {255, 255, 255});
	sprite(flare_texture, .100f, {57, 43, 28});
}

void QuestSkyClearColor(float rgb[3])
{
	RGB16 color = {128, 128, 128};
	calc_sky_brightness(&color);
	const float factor = 1.f / (31 * 128);
	rgb[0] = (questSkyZenith & 31) * color.r * factor;
	rgb[1] = ((questSkyZenith >> 5) & 31) * color.g * factor;
	rgb[2] = ((questSkyZenith >> 10) & 31) * color.b * factor;
	QuestTintSkyClear(rgb);
}

void DrawQuestSkyDome(const VECTOR& cameraOrigin)
{
	if (GameLevel == CITY_GARAGE) return;
	if (QuestHasDaySun()) DrawQuestSun();
	RGB16 color = {128, 128, 128};
	calc_sky_brightness(&color);
	// Expand the disc mesh to its render distance before applying head motion.
	// Its vertical offset is part of the city panorama and rotates with the city.
	const int scale = QuestHorizonScale();
	const VECTOR offset = {
		cameraOrigin.vx - camera_position.vx,
		cameraOrigin.vy - camera_position.vy + sky_y_offset[CityAssetSet(GameLevel)] * scale,
		cameraOrigin.vz - camera_position.vz
	};
	const int quadrants[] = {0, 2, 3, 1};
	for (int side = 0; side < 4; ++side)
	{
		MODEL* model = modelpointers[quadrants[side]];
		if (!model->num_vertices || !model->num_polys) continue;
		const auto* verts = GET_MODEL_DATA(SVECTOR, model, vertices);
		QuestEyePoint points[256]; // byte-sized indices in POLYFT4
		for (int i = 0; i < MIN(256, model->num_vertices); ++i)
		{
			const float x = verts[i].vx * scale + offset.vx;
			const float y = verts[i].vy * scale + offset.vy;
			const float z = verts[i].vz * scale + offset.vz;
			points[i] = QuestSkyToEye(x, y, z);
		}
		PlotHorizonFaces(model, HorizonLookup[CityAssetSet(GameLevel)][side], color,
			[&](const POLYFT4* face, int texture, int r, int g, int b, bool reflected) {
				auto& quad = QuestAddWorldQuad(current->ot + OTSIZE - 1);
				if (reflected) setcode(&quad, questWaterBackdropCode);
				else quad.tag.pgxp_index = questSkyMarker;
				quad.points[0] = points[face->v0];
				quad.points[1] = points[face->v1];
				quad.points[2] = points[face->v2];
				quad.points[3] = points[face->v3];
				const auto& uv = skytexuv[texture];
				const unsigned char coords[4][2] = {
					{uv.u2, uv.v2}, {uv.u3, uv.v3}, {uv.u1, uv.v1}, {uv.u0, uv.v0}
				};
				memcpy(quad.uv, coords, sizeof(coords));
				quad.tag.pad0 = r;
				quad.tag.pad1 = g;
				quad.tag.pad2 = b;
				quad.clut = skyclut[texture];
				quad.tpage = skytpage[texture];
			});
	}
	// All four disc panoramas end at Y=124 on a ring of radius 201.
	// Close its underside for a player leaning over the edge of the map.
	auto& cap = QuestAddWorldQuad(current->ot + OTSIZE - 1);
	setcode(&cap, questWaterBackdropCode);
	cap.tpage = questFlatPage;
	const int radius = 201 * scale;
	const int y = offset.vy + 124 * scale;
	cap.points[0] = QuestSkyToEye(offset.vx-radius, y, offset.vz-radius);
	cap.points[1] = QuestSkyToEye(offset.vx+radius, y, offset.vz-radius);
	cap.points[2] = QuestSkyToEye(offset.vx+radius, y, offset.vz+radius);
	cap.points[3] = QuestSkyToEye(offset.vx-radius, y, offset.vz+radius);
}
#endif

// [D] [T]
void DrawSkyDome(void)
{
	RGB16 skycolor = { 128,128,128 };
	VECTOR skyOfs = dummy;

	calc_sky_brightness(&skycolor);

	skyOfs.vy = sky_y_offset[CityAssetSet(GameLevel)];
	gte_SetRotMatrix(&inv_camera_matrix);
	gte_SetTransVector(&skyOfs);

	// draw full sky - no need in frustrum culling
	PlotHorizonMDL(modelpointers[0], HorizonLookup[CityAssetSet(GameLevel)][0], &skycolor);
	PlotHorizonMDL(modelpointers[2], HorizonLookup[CityAssetSet(GameLevel)][1], &skycolor);
	PlotHorizonMDL(modelpointers[3], HorizonLookup[CityAssetSet(GameLevel)][2], &skycolor);
	PlotHorizonMDL(modelpointers[1], HorizonLookup[CityAssetSet(GameLevel)][3], &skycolor);

}

