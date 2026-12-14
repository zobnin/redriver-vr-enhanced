#include "driver2.h"
#include "cars.h"
#include "texture.h"
#include "overmap.h"
#include "draw.h"
#include "mission.h"
#include "system.h"
#include "debris.h"
#include "main.h"
#include "camera.h"
#include "handling.h"
#include "cosmetic.h"
#include "shadow.h"
#include "civ_ai.h"
#include "mc_snd.h"
#include "gamesnd.h"
#include "players.h"
#include "cutscene.h"
#include "convert.h"
#include "glaunch.h"
#include "ASM/rndrasm.h"
#ifdef REDRIVER2_ENHANCED
#include <math.h>
#include <vector>
#include <algorithm>
#include <array>
#include "sky.h"
#include "world_quad.h"
#include "driver_seat.h"
#include "distant_cars.h"
#include "actor_appearance.h"
#include "street_events.h"
#include "scenery.h"
#include "car_normals.h"

struct QuestPaintLighting
{
	const signed char (*normals)[4];	// eye-space normal of each shading slot, times 127
	const u_short* colours;				// PSX lighting at night and in the garage, null for outdoor daylight
	float fade;
};

// Body triangles address their corners' shading slots with 10 bits each.
#define CAR_SLOT(indices, corner) (((indices) >> (10 * (corner))) & 1023)
static_assert(CarNormals::maxSlots <= 1024, "slot indices have 10 bits");

namespace {
bool UseDaylightPaint()
{
	return GameLevel != CITY_GARAGE && gTimeOfDay != TIME_NIGHT;
}

// Shading slots of a resident body: crease-aware corner normals when they could be
// generated, otherwise the disc's own normals.
struct BodyNormals {
	CarNormals::Mesh mesh;
	std::vector<SVECTOR> normals;
	int vertexCount = 0;
	bool generated = false;
	unsigned generation = 0;
};
BodyNormals bodyNormals[2][MAX_CAR_RESIDENT_MODELS]; // [detail][model]
unsigned bodyNormalsGeneration;

// The normals of each car's current, possibly dented, vertices.
struct CarBodyNormals {
	const BodyNormals* body = nullptr;
	unsigned generation = 0;
	uint32_t hash = 0;
	SVECTOR normals[CarNormals::maxSlots];
};
CarBodyNormals carBodyNormals[MAX_CARS];
u_short carSlotColour[MAX_CARS][CarNormals::maxSlots];

SVECTOR ToSvector(const CarNormals::Vec& n)
{
	return {short(lroundf(n.x * ONE)), short(lroundf(n.y * ONE)), short(lroundf(n.z * ONE)), 0};
}

std::vector<CarNormals::Vec> Positions(const SVECTOR* vertices, int count)
{
	std::vector<CarNormals::Vec> out(count);
	for (int i = 0; i < count; ++i)
		out[i] = {float(vertices[i].vx), float(vertices[i].vy), float(vertices[i].vz)};
	return out;
}

// Gives the body triangles of a freshly built mesh their shading slots.
void BuildBodyNormals(int index, int detail, MODEL* model, CAR_MODEL& car)
{
	BodyNormals& body = bodyNormals[detail ? 1 : 0][index];
	body = BodyNormals();
	body.generation = ++bodyNormalsGeneration;
	body.vertexCount = model->num_vertices;

	const int originalCount = model->point_normals ? model->num_point_normals : 0;
	const SVECTOR* original = originalCount ? GET_MODEL_DATA(SVECTOR, model, point_normals) : nullptr;
	const SVECTOR* vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
	const std::vector<CarNormals::Vec> positions = Positions(vertices, model->num_vertices);

	// A quad was split into (v0 v1 v2) and (v0 v2 v3), both with its original index.
	CarNormals::Mesh& mesh = body.mesh;
	std::vector<int> triangleFace(car.numGT3);
	std::vector<std::array<uint8_t, 3>> triangleCorners(car.numGT3);
	bool usable = model->num_vertices <= MAX_DENTING_VERTS;
	for (int i = 0; usable && i < car.numGT3; ++i)
	{
		const u_int a = car.pGT3[i].vindices;
		const int v0 = a & 255, v1 = a >> 8 & 255, v2 = a >> 16 & 255;
		usable = v0 < model->num_vertices && v1 < model->num_vertices && v2 < model->num_vertices;
		triangleFace[i] = int(mesh.faces.size());
		triangleCorners[i] = {0, 1, 2};
		if (i + 1 < car.numGT3 && car.pGT3[i + 1].originalindex == car.pGT3[i].originalindex)
		{
			const u_int b = car.pGT3[i + 1].vindices;
			const int v3 = b >> 16 & 255;
			if ((b & 255) == v0 && (b >> 8 & 255) == v2 && v3 < model->num_vertices &&
				v3 != v0 && v3 != v1 && v3 != v2 && v0 != v1 && v1 != v2 && v0 != v2)
			{
				mesh.faces.push_back({{uint8_t(v0), uint8_t(v1), uint8_t(v2), uint8_t(v3)}, 4});
				triangleFace[i + 1] = triangleFace[i];
				triangleCorners[i + 1] = {0, 2, 3};
				++i;
				continue;
			}
		}
		mesh.faces.push_back({{uint8_t(v0), uint8_t(v1), uint8_t(v2), 0}, 3});
	}

	if (usable && !mesh.faces.empty())
	{
		// Follow the disc's normals. Like the physics, they place a body vertex v at -v,
		// so outward there points towards the middle of the vertex list.
		float towardsOriginal = 0.f, outwards = 0.f;
		CarNormals::Vec middle{};
		for (const auto& p : positions)
			middle = {middle.x + p.x / positions.size(), middle.y + p.y / positions.size(), middle.z + p.z / positions.size()};
		for (int i = 0; i < car.numGT3; ++i)
		{
			const auto& face = mesh.faces[triangleFace[i]];
			const CarNormals::Vec n = CarNormals::faceNormal(mesh, face, positions.data());
			const float l = sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
			if (l <= 0.f) continue;
			for (int k = 0; k < 3; ++k)
			{
				const int normal = car.pGT3[i].nindices >> (8 * k) & 255;
				if (normal < originalCount)
					towardsOriginal += (n.x*original[normal].vx + n.y*original[normal].vy + n.z*original[normal].vz) / (l * ONE);
				const auto& p = positions[face.v[triangleCorners[i][k]]];
				outwards += (n.x*(p.x - middle.x) + n.y*(p.y - middle.y) + n.z*(p.z - middle.z)) / l;
			}
		}
		mesh.winding = (fabsf(towardsOriginal) > 1.f ? towardsOriginal : -outwards) < 0.f ? -1.f : 1.f;

		// Sharper models need a wider crease to fit their slots.
		for (float crease = CarNormals::creaseDegrees; crease <= 120.f && !body.generated; crease += 15.f)
			body.generated = CarNormals::build(mesh, positions.data(), crease);
	}

	if (body.generated)
	{
		std::vector<CarNormals::Vec> normals(mesh.slots());
		CarNormals::evaluate(mesh, positions.data(), normals.data());
		for (const auto& n : normals)
			body.normals.push_back(ToSvector(n));
		for (int i = 0; i < car.numGT3; ++i)
		{
			int indices = 0;
			for (int k = 0; k < 3; ++k)
				indices |= mesh.cornerSlot[triangleFace[i] * 4 + triangleCorners[i][k]] << (10 * k);
			car.pGT3[i].nindices = indices;
		}
		return;
	}

	// Keep the disc's shading, renumbered for 10-bit slots.
	body.mesh = CarNormals::Mesh();
	body.normals.assign(original, original + originalCount);
	if (body.normals.empty())
		body.normals.push_back({0, -ONE, 0, 0});
	for (int i = 0; i < car.numGT3; ++i)
	{
		int indices = 0;
		for (int k = 0; k < 3; ++k)
		{
			const int normal = car.pGT3[i].nindices >> (8 * k) & 255;
			indices |= (normal < int(body.normals.size()) ? normal : 0) << (10 * k);
		}
		car.pGT3[i].nindices = indices;
	}
}

// The shading normals of a body with the given vertices, in model space (ONE long).
// changed is set when they differ from the car's previous call.
const SVECTOR* CurrentBodyNormals(int model, int detail, int carId, const SVECTOR* vertices, int& count, bool* changed = nullptr)
{
	const BodyNormals& body = bodyNormals[detail ? 1 : 0][model];
	count = int(body.normals.size());
	if (!body.generated || !vertices || unsigned(carId) >= MAX_CARS)
		return body.normals.data();

	uint32_t hash = 2166136261u;
	for (int i = 0; i < body.vertexCount; ++i)
		for (short c : {vertices[i].vx, vertices[i].vy, vertices[i].vz})
			hash = (hash ^ uint16_t(c)) * 16777619u;

	CarBodyNormals& cache = carBodyNormals[carId];
	if (cache.body == &body && cache.generation == body.generation && cache.hash == hash)
		return cache.normals;

	const std::vector<CarNormals::Vec> positions = Positions(vertices, body.vertexCount);
	std::vector<CarNormals::Vec> normals(count);
	CarNormals::evaluate(body.mesh, positions.data(), normals.data());
	for (int i = 0; i < count; ++i)
		cache.normals[i] = ToSvector(normals[i]);
	cache.body = &body;
	cache.generation = body.generation;
	cache.hash = hash;
	if (changed)
		*changed = true;
	return cache.normals;
}
} // namespace
#endif

struct plotCarGlobals
{
	u_char* primptr;
	OTTYPE* ot;
	u_int intensity;
	u_short* pciv_clut;
	u_char* damageLevel;
#ifdef REDRIVER2_ENHANCED
	const QuestPaintLighting* paint;
#endif
};


#define CAR_LOD_SWITCH_DISTANCE switch_detail_distance

MATRIX light_matrix =
{ 
	{ 
		{ 4096, 0, 0 }, 
		{ 0, 0, 0 }, 
		{ 0, 0, 0 }
	}, 
	{ 0, 0, 0 } 
};

MATRIX colour_matrix =
{ 
	{ 
		{ 4032, 0, 0 }, 
		{ 3936, 0, 0 }, 
		{ 3520, 0, 0 }
	}, 
	{ 0, 0, 0 } 
};

// PHYSICS
CAR_DATA car_data[MAX_CARS + 2];	// all cars + Tanner cbox + Camera cbox

HUBCAP gHubcap;

MODEL* gHubcapModelPtr;
MODEL* gCleanWheelModelPtr;
MODEL* gFastWheelModelPtr;
MODEL* gDamWheelModelPtr;

// active cars
CAR_DATA* active_car_list[MAX_CARS];

u_char lightsOnDelay[MAX_CARS];
short FrontWheelRotation[MAX_CARS]; // offset 0x0
short BackWheelRotation[MAX_CARS]; // offset 0x30

SVECTOR gTempCarVertDump[MAX_CARS][MAX_DENTING_VERTS];

DENTUVS *gTempCarUVPtr;
DENTUVS gTempHDCarUVDump[MAX_CARS][MAX_DENTING_UVS];
DENTUVS gTempLDCarUVDump[MAX_CARS][MAX_DENTING_LOD_UVS];

CAR_MODEL NewCarModel[MAX_CAR_RESIDENT_MODELS];
CAR_MODEL NewLowCarModel[MAX_CAR_RESIDENT_MODELS];

MODEL* gCarLowModelPtr[MAX_CAR_RESIDENT_MODELS];
MODEL* gCarDamModelPtr[MAX_CAR_RESIDENT_MODELS];
MODEL* gCarCleanModelPtr[MAX_CAR_RESIDENT_MODELS];

#ifdef REDRIVER2_ENHANCED
// A cosmetics socket can lie behind the actual lamp lens. Cache the triangle
// hit in the clean mesh, then follow that triangle in the current dented body.
namespace {
    struct LampFace {
        int x, y, sign, indices = -1;
        float weights[3]{};
    };
    std::vector<LampFace> lampFaces[MAX_CAR_RESIDENT_MODELS];
    struct RoofBar {
        bool ready{};
        int left{}, right{}, front{}, rear{}, top{};
    };
    RoofBar roofBars[MAX_CAR_RESIDENT_MODELS];

    LampFace findLampFace(int model, int x, int y, int sign) {
        LampFace hit{x, y, sign};
        auto* mesh = gCarCleanModelPtr[model];
        const auto* vertices = GET_MODEL_DATA(SVECTOR, mesh, vertices);
        const auto& body = NewCarModel[model];
        float outer = 0;
        auto scan = [&](const CAR_POLY* faces, int count) {
            for (int i = 0; i < count; ++i) {
                const int ids = faces[i].vindices;
                const int ia = ids & 255, ib = (ids >> 8) & 255, ic = (ids >> 16) & 255;
                if (MAX(ia, MAX(ib, ic)) >= MIN(mesh->num_vertices, MAX_DENTING_VERTS))
                    continue;
                const auto &a = vertices[ia], &b = vertices[ib], &c = vertices[ic];
                const int ux = b.vx - a.vx, uy = b.vy - a.vy, vx = c.vx - a.vx, vy = c.vy - a.vy;
                const int det = ux * vy - uy * vx;
                if (!det)
                    continue;
                const float u = float((x - a.vx) * vy - (y - a.vy) * vx) / det,
                            v = float(ux * (y - a.vy) - uy * (x - a.vx)) / det;
                if (u < 0 || v < 0 || u + v > 1.f)
                    continue;
                const float z = sign * (a.vz + u * (b.vz - a.vz) + v * (c.vz - a.vz));
                if (z <= outer)
                    continue;
                outer = z;
                hit.indices = ids;
                hit.weights[0] = 1 - u - v;
                hit.weights[1] = u;
                hit.weights[2] = v;
            }
        };
        scan(body.pGT3, body.numGT3);
        scan(body.pFT3, body.numFT3);
        scan(body.pB3, body.numB3);
        return hit;
    }
}

SVECTOR QuestBeaconCentre(const CAR_DATA& car, int side) {
    const auto& cos = *car.ap.carCos;
    const int slot = car.ap.model;
    auto* mesh = unsigned(slot) < MAX_CAR_RESIDENT_MODELS ? gCarCleanModelPtr[slot] : nullptr;
    if (!mesh || !mesh->num_vertices)
        return {short(cos.cog.vx + side * cos.policeLight.vx), short(cos.cog.vy + cos.policeLight.vy),
                short(cos.cog.vz + cos.policeLight.vz)};
    auto& bar = roofBars[slot];
    if (!bar.ready) {
        const SVECTOR* v = GET_MODEL_DATA(SVECTOR, mesh, vertices);
        bar.top = std::min_element(v, v + mesh->num_vertices,
            [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; })->vy;
        bar.left = bar.front = 32767;
        bar.right = bar.rear = -32768;
        for (int i = 0; i < mesh->num_vertices; ++i) {
            if (v[i].vy > bar.top + 5) continue;
            bar.left = MIN(bar.left, v[i].vx);
            bar.right = MAX(bar.right, v[i].vx);
            bar.front = MIN(bar.front, v[i].vz);
            bar.rear = MAX(bar.rear, v[i].vz);
        }
        bar.ready = true;
    }
    const float scale = ActiveCheats.cheat13 ? .5f : 1.f;
    const int x = (bar.left + bar.right) / 2 + side * (bar.right - bar.left) * 3 / 8;
    return {short(cos.cog.vx + x * scale), short(cos.cog.vy + (bar.top + 6) * scale),
            short(cos.cog.vz + (bar.front + bar.rear) * scale / 2)};
}

SVECTOR QuestCarLampSocket(const CAR_DATA& car, SVECTOR socket, bool front) {
    const int sign = front ? -1 : 1, model = car.ap.model;
    if (unsigned(model) >= MAX_CAR_RESIDENT_MODELS || unsigned(car.id) >= MAX_CARS || !gCarCleanModelPtr[model])
        return socket;
    const auto& cog = car.ap.carCos->cog;
    const int x = socket.vx - cog.vx, y = socket.vy - cog.vy;
    auto& cache = lampFaces[model];
    auto it = std::find_if(cache.begin(), cache.end(),
                           [&](const LampFace& f) { return f.x == x && f.y == y && f.sign == sign; });
    if (it == cache.end()) {
        cache.push_back(findLampFace(model, x, y, sign));
        it = cache.end() - 1;
    }
    if (it->indices >= 0) {
        float z = cog.vz;
        for (int k = 0; k < 3; ++k)
            z += it->weights[k] * gTempCarVertDump[car.id][(it->indices >> (k * 8)) & 255].vz;
        socket.vz = sign * MAX(sign * socket.vz, int(lroundf(sign * z)));
    }
    socket.vz += sign * 7; // About 3 cm of lens clearance; surrounding scenery still occludes it.
    return socket;
}
#endif

// pedestrian palette at 0 and next are cars
// model_id, texture_number, palette
u_short civ_clut[10][TEXTURE_PALETTES_PER_PAGE][6];

#define MAX_CAR_POLYS	(200 * 2) * MAX_CAR_RESIDENT_MODELS

int whichCP = 0;
int baseSpecCP = 0;
CAR_POLY carPolyBuffer[MAX_CAR_POLYS + 1];

char LeftLight = 0;
char RightLight = 0;
char TransparentObject = 0;

static inline void ProjectCarTriangle(unsigned indices)
{
#if defined(REDRIVER2_ENHANCED) && USE_PGXP
	PGXP_RTPTIndexed(indices);
#else
	gte_rtpt();
#endif
}

// [D] [T]
void plotCarPolyB3(int numTris, CAR_POLY *src, SVECTOR *vlist, plotCarGlobals *pg)
{
	int Z;
	int indices;
	u_int FT3rgb;
	SVECTOR *v2;
	SVECTOR *v1;
	SVECTOR *v0;
	POLY_F3 *prim;
	OTTYPE *ot;

	prim = (POLY_F3 *)pg->primptr;
	FT3rgb = pg->intensity;
	ot = pg->ot;

	while (numTris > 0)
	{
		indices = src->vindices;
		v0 = vlist + (indices & 0xff);
		v1 = vlist + (indices >> 8 & 0xff);
		v2 = vlist + (indices >> 16 & 0xff);

		gte_ldv3(v0, v1, v2);

		ProjectCarTriangle(indices);

		gte_nclip();
		gte_stopz(&Z);
		gte_avsz3();

		if (Z > -1) 
		{
			*(u_int*)&prim->r0 = FT3rgb | 0x20000000;

			gte_stsxy3(&prim->x0, &prim->x1, &prim->x2);

			gte_stotz(&Z);

			setPolyF3(prim);
			addPrim(ot + (Z >> 1), prim);

			prim++;
		}

		numTris--;
		src++;
	}

	pg->primptr = (unsigned char*)prim;
}

// [D] [T]
void plotCarPolyFT3(int numTris, CAR_POLY *src, SVECTOR *vlist, plotCarGlobals *pg)
{
	int indices;
	int ofse;
	SVECTOR *v2;
	SVECTOR *v1;
	SVECTOR *v0;
	int Z;
	POLY_FT3 *prim;
	OTTYPE *ot;
	int FT3rgb;
	int reg;

	prim = (POLY_FT3 *)pg->primptr;
	FT3rgb = pg->intensity | 0x24000000;
	ot = pg->ot;

	gte_ldrgb(&FT3rgb);

	while (numTris > 0)
	{
		indices = src->vindices;
		v0 = vlist + (indices & 0xff);
		v1 = vlist + (indices >> 8 & 0xff);
		v2 = vlist + (indices >> 16 & 0xff);

		gte_ldv3(v0, v1, v2);

		ProjectCarTriangle(indices);

		gte_nclip();
		gte_stopz(&Z);
		gte_avsz3();

		if (Z > -1) 
		{
			ofse = pg->damageLevel[src->originalindex];
			*(u_int*)&prim->r0 = FT3rgb;
			*(u_int*)&prim->u0 = src->clut_uv0 + ofse;
			*(u_int*)&prim->u1 = src->tpage_uv1 + ofse;
			*(u_int*)&prim->u2 = src->uv3_uv2 + ofse;

			gte_stsxy3(&prim->x0, &prim->x1, &prim->x2);

			gte_stotz(&Z);

			setPolyFT3(prim);
			addPrim(ot + (Z >> 1), prim);

			prim++;
		}
		numTris--;
		src++;
	}

	pg->primptr = (unsigned char*)prim;
}

#ifdef REDRIVER2_ENHANCED
typedef QuestCarPaintTri CarBodyPrim;

static void SetQuestPaint(POLY_GT3* prim, const CAR_POLY& face, const QuestPaintLighting* paint)
{
	setcode(prim, questCarPaintCode);
	setlen(prim, questCarPaintLength);
	prim->p1 = prim->p2 = 0;
	prim->pad2 = lroundf(127.f * paint->fade) << 8;
	auto* tri = reinterpret_cast<QuestCarPaintTri*>(prim);
	for (int corner = 0; corner < 3; ++corner)
		memcpy(tri->normal[corner], paint->normals[CAR_SLOT(face.nindices, corner)], 4);
}
#else
typedef POLY_GT3 CarBodyPrim;
#endif

// The lighting of a body triangle's corners.
static void SetCarCornerColours(POLY_GT3* prim, u_int indices, const SVECTOR* nlist, const plotCarGlobals* pg)
{
	u_int r0, r1, r2;
#ifdef REDRIVER2_ENHANCED
	const u_short* colours = pg->paint->colours;
	if (!colours)
	{
		// Pass the current time/weather intensity through. The shader supplies the sun.
		*(u_int*)&prim->r0 = *(u_int*)&prim->r1 = *(u_int*)&prim->r2 = pg->intensity;
		return;
	}
	r0 = colours[CAR_SLOT(indices, 0)];
	r1 = colours[CAR_SLOT(indices, 1)];
	r2 = colours[CAR_SLOT(indices, 2)];
#else
	r0 = (u_int)(ushort)nlist[indices & 0xff].pad;
	r1 = (u_int)(ushort)nlist[indices >> 8 & 0xff].pad;
	r2 = (u_int)(ushort)nlist[indices >> 16 & 0xff].pad;
#endif
	*(u_int*)&prim->r0 = (r0 & 0xff) << 0x10 | r0;
	*(u_int*)&prim->r1 = (r1 & 0xff) << 0x10 | r1;
	*(u_int*)&prim->r2 = (r2 & 0xff) << 0x10 | r2;
}

// [D] [T]
void plotCarPolyGT3(int numTris, CAR_POLY *src, SVECTOR *vlist, SVECTOR *nlist, plotCarGlobals *pg, int palette)
{
	int Z;
	int otz;	
	SVECTOR* v2;
	SVECTOR *v1;
	SVECTOR *v0;
	u_int indices;
	POLY_GT3 *prim;
	int ofse;

	prim = (POLY_GT3 *)pg->primptr;

	int GT3rgb = pg->intensity | 0x34000000;
	gte_ldrgb(&GT3rgb);

	while (numTris > 0)
	{
		indices = src->vindices;

		v0 = vlist + (indices & 0xff);
		v1 = vlist + (indices >> 8 & 0xff);
		v2 = vlist + (indices >> 16 & 0xff);

		gte_ldv3(v0, v1, v2);

		ProjectCarTriangle(indices);
		gte_nclip();

		gte_stopz(&Z);

		gte_avsz3();
		
		gte_stotz(&otz);

		if (Z > -1 && otz > 0)
		{
			SetCarCornerColours(prim, src->nindices, nlist, pg);

			ofse = pg->damageLevel[src->originalindex];

			*(u_int*)&prim->u0 = pg->pciv_clut[(src->clut_uv0 >> 0x10) + palette] << 0x10 | (src->clut_uv0 & 0xffff) + ofse;
			*(u_int*)&prim->u1 = src->tpage_uv1 + ofse;
			*(u_int*)&prim->u2 = src->uv3_uv2 + ofse;

			gte_stsxy3(&prim->x0, &prim->x1, &prim->x2);

			setPolyGT3(prim);
#ifdef REDRIVER2_ENHANCED
			SetQuestPaint(prim, *src, pg->paint);
#endif
			addPrim(pg->ot + (otz >> 1), prim);

			prim = (POLY_GT3*)((CarBodyPrim*)prim + 1);
		}

		src++;
		numTris--;
	}

	pg->primptr = (unsigned char*)prim;
}


#ifdef DYNAMIC_LIGHTING
void plotCarPolyGT3Lit(int numTris, CAR_POLY* src, SVECTOR* vlist, SVECTOR* nlist, plotCarGlobals* pg, int palette)
{
	int Z;
	int otz;
	SVECTOR* v2;
	SVECTOR* v1;
	SVECTOR* v0;
	u_int indices;
	POLY_GT3* prim;
	int ofse;

	prim = (POLY_GT3*)pg->primptr;

	int GT3rgb = pg->intensity | 0x34000000;
	gte_ldrgb(&GT3rgb);

	while (numTris > 0)
	{
		indices = src->vindices;

		v0 = vlist + (indices & 0xff);
		v1 = vlist + (indices >> 8 & 0xff);
		v2 = vlist + (indices >> 16 & 0xff);

		gte_ldv3(v0, v1, v2);

		ProjectCarTriangle(indices);
		gte_nclip();

		gte_stopz(&Z);

		gte_avsz3();

		gte_stotz(&otz);

		if (Z > -1 && otz > 0)
		{
			SetCarCornerColours(prim, src->nindices, nlist, pg);

			ofse = pg->damageLevel[src->originalindex];

			*(u_int*)&prim->u0 = pg->pciv_clut[(src->clut_uv0 >> 0x10) + palette] << 0x10 | (src->clut_uv0 & 0xffff) + ofse;
			*(u_int*)&prim->u1 = src->tpage_uv1 + ofse;
			*(u_int*)&prim->u2 = src->uv3_uv2 + ofse;

			gte_stsxy3(&prim->x0, &prim->x1, &prim->x2);

			SVECTOR tmpPos;
			gte_ldv0(v0);
			gte_rtps();
			gte_stsv(&tmpPos);
			GetDLightLevel(&tmpPos, (u_int*)&prim->r0);

			gte_ldv0(v1);
			gte_rtps();
			gte_stsv(&tmpPos);
			GetDLightLevel(&tmpPos, (u_int*)&prim->r1);

			gte_ldv0(v2);
			gte_rtps();
			gte_stsv(&tmpPos);
			GetDLightLevel(&tmpPos, (u_int*)&prim->r2);

			setPolyGT3(prim);
#ifdef REDRIVER2_ENHANCED
			SetQuestPaint(prim, *src, pg->paint);
#endif
			addPrim(pg->ot + (otz >> 1), prim);

			prim = (POLY_GT3*)((CarBodyPrim*)prim + 1);
		}

		src++;
		numTris--;
	}

	pg->primptr = (unsigned char*)prim;
}
#endif // DYNAMIC_LIGHTING


// [D] [T]
void plotCarPolyGT3nolight(int numTris, CAR_POLY *src, SVECTOR *vlist, plotCarGlobals *pg, int palette)
{
	int Z;
	int otz;
	SVECTOR* v2;
	SVECTOR* v1;
	SVECTOR* v0;
	u_int indices;
	POLY_FT3* prim;
	int ofse;

	prim = (POLY_FT3*)pg->primptr;

	int GT3rgb = pg->intensity | 0x34000000;
	gte_ldrgb(&GT3rgb);

	while (numTris > 0)
	{
		indices = src->vindices;

		v0 = vlist + (indices & 0xff);
		v1 = vlist + (indices >> 8 & 0xff);
		v2 = vlist + (indices >> 16 & 0xff);

		gte_ldv3(v0, v1, v2);

		ProjectCarTriangle(indices);
		gte_nclip();
		gte_stopz(&Z);

		gte_avsz3();
		gte_stotz(&otz);

		if (Z > -1 && otz > 0)
		{
			*(u_int*)&prim->r0 = GT3rgb;

			ofse = pg->damageLevel[src->originalindex];

			*(u_int*)&prim->u0 = pg->pciv_clut[(src->clut_uv0 >> 0x10) + palette] << 0x10 | (src->clut_uv0 & 0xffff) + ofse;
			*(u_int*)&prim->u1 = src->tpage_uv1 + ofse;
			*(u_int*)&prim->u2 = src->uv3_uv2 + ofse;

			gte_stsxy3(&prim->x0, &prim->x1, &prim->x2);

			setPolyFT3(prim);
			addPrim(pg->ot + (otz >> 1), prim);

			prim++;
		}

		src++;
		numTris--;
	}

	pg->primptr = (unsigned char*)prim;
}

MATRIX save_colour_matrix;
MATRIX save_light_matrix;

// [D] [T]
void setupLightingMatrices(void)
{
	gte_ReadColorMatrix(&save_colour_matrix);
	gte_ReadLightMatrix(&save_light_matrix);

	gte_SetColorMatrix(&colour_matrix);
	gte_SetLightMatrix(&light_matrix);

	if (gTimeOfDay == TIME_NIGHT)
	{
		gte_SetBackColor(48, 48, 48);
	}
	else
	{
		gte_SetBackColor(140, 140, 140);
	}
}

// [D] [T]
void restoreLightingMatrices(void)
{
	gte_SetColorMatrix(&save_colour_matrix);
	gte_SetLightMatrix(&save_light_matrix);
}

// [D] [T]
void ComputeCarLightingLevels(CAR_DATA* cp, char detail)
{
	MATRIX scratchPadMat;

	int doLight;
	int orW, orY;
	MODEL* model;
	int num_norms, count;
	SVECTOR* ppads;
	SVECTOR* norms;
	SVECTOR colour, lightsourcevector;
	CVECTOR c0, c1, c2;
	u_int GT3rgb;

	if (gTimeOfDay == TIME_NIGHT)
	{
		lightsourcevector = night_vectors[CityAssetSet(GameLevel)];
		colour = night_colours[CityAssetSet(GameLevel)];
	}
	else
	{
		lightsourcevector = day_vectors[CityAssetSet(GameLevel)];
		colour = day_colours[CityAssetSet(GameLevel)];
	}

	InvertMatrix(&cp->hd.where, &scratchPadMat);
	SetRotMatrix(&scratchPadMat);

	gte_ldv0(&lightsourcevector);
	gte_rtv0();
	gte_stsv(light_matrix.m[0]);

	colour_matrix.m[0][0] = colour.vx;
	colour_matrix.m[1][0] = colour.vy;
	colour_matrix.m[2][0] = colour.vz;

#ifdef REDRIVER2_ENHANCED
	// The underbody still uses the matrices above. Avoid baking a second,
	// fixed-direction light into the paint before sampling the city shadow map.
	if (UseDaylightPaint())
		return;
#endif

	orY = ABS(cp->st.n.orientation[1] - cp->ap.qy);
	orW = ABS(cp->st.n.orientation[3] - cp->ap.qw);

	doLight = 0;

	if ((orY + orW > 200) || (cp->lowDetail != (detail | lightning)))
		doLight = 1;

	if ((M_BIT(gTimeOfDay) & (M_BIT(TIME_DAWN) | M_BIT(TIME_DUSK))) && (cp->id & 15) == (CameraCnt & 15))
		doLight = 1;

#ifdef REDRIVER2_ENHANCED
	// The shading normals follow the dented vertices; relight when they change.
	model = detail ? gCarCleanModelPtr[cp->ap.model] : gCarLowModelPtr[cp->ap.model];
	bool bent = false;
	if (!model || unsigned(cp->id) >= MAX_CARS)
		return;
	norms = (SVECTOR*)CurrentBodyNormals(cp->ap.model, detail, cp->id,
		detail ? gTempCarVertDump[cp->id] : GET_MODEL_DATA(SVECTOR, model, vertices), num_norms, &bent);
	if (bent)
		doLight = 1;
#endif

	if (doLight)
	{
		setupLightingMatrices();

		GT3rgb = combointensity & 0xffffffU | 0x34000000;
		gte_ldrgb(&GT3rgb);

		cp->ap.qy = cp->st.n.orientation[1];
		cp->ap.qw = cp->st.n.orientation[3];
		cp->lowDetail = detail | lightning;

#ifdef REDRIVER2_ENHANCED
		u_short* colours = carSlotColour[cp->id];
		for (count = 0; count < num_norms; count += 3)
		{
			const int remain = num_norms - count;
			gte_ldv3(&norms[0], &norms[remain > 1 ? 1 : 0], &norms[remain > 2 ? 2 : 0]);
			gte_ncct();
			gte_strgb3(&c0, &c1, &c2);

			colours[0] = *(u_short*)&c0;
			if (remain > 1) colours[1] = *(u_short*)&c1;
			if (remain > 2) colours[2] = *(u_short*)&c2;
			norms += 3;
			colours += 3;
		}
#else
		model = detail ? gCarCleanModelPtr[cp->ap.model] : gCarLowModelPtr[cp->ap.model];
		num_norms = model->num_point_normals;
		norms = GET_MODEL_DATA(SVECTOR, model, point_normals);

		ppads = gTempCarVertDump[cp->id];
		for (count = 0; count < num_norms; count += 3)
		{
			const int remain = num_norms - count;
			gte_ldv3(&norms[0], &norms[remain > 1 ? 1 : 0], &norms[remain > 2 ? 2 : 0]);
			gte_ncct();
			gte_strgb3(&c0, &c1, &c2);

			ppads[0].pad = *(short*)&c0;
			if (remain > 1) ppads[1].pad = *(short*)&c1;
			if (remain > 2) ppads[2].pad = *(short*)&c2;
			norms += 3;
			ppads += 3;
		}
#endif

		restoreLightingMatrices();
	}
}

unsigned CarWheelColour(int wheel, int face)
{
    if (face >= 2) return 0;
    unsigned light = combointensity & 0xffffff;
    if (gTimeOfDay == TIME_NIGHT)
        light = ((light & 255) / 3) * 0x010101;
    return ((face ^ (wheel >> 1)) & 1) ? (light & 0xfcfcfc) >> 2 : light;
}

// [D] [T]
static void DrawWheelObject(MODEL* model, SVECTOR* verts, int transparent, int wheelnum)
{
	ushort clut;
	ushort tpage;
	int i;
	int Z;
	int otZ;
	POLY_FT4* poly;
	POLYFT4* src;

	src = GET_MODEL_DATA(POLYFT4, model, poly_block);
	poly = (POLY_FT4*)current->primptr;

	clut = texture_cluts[src->texture_set][src->texture_id];
	tpage = texture_pages[src->texture_set] | 0x20;

	// MangleWheelModels puts both rim faces first, followed by two tread planes.
	for (i = 0; i < model->num_polys; ++i)
	{
		gte_ldv3(&verts[src->v0], &verts[src->v1], &verts[src->v2]);

		gte_rtpt();
		gte_nclip();

		gte_stopz(&Z);
		gte_stsxy0(&poly->x0);

		gte_ldv0(&verts[src->v3]);

		gte_rtps();
		gte_avsz4();

		gte_stotz(&otZ);

		if (otZ > 2)
		{
			setPolyFT4(poly);
			addPrim(current->ot + (otZ >> 1) + 5, poly);

            *(u_int*)&poly->r0 = 0x2c000000 | (Z < 0 ? 0 : CarWheelColour(wheelnum, i));

			setSemiTrans(poly, transparent);

			gte_stsxy3(&poly->x1, &poly->x3, &poly->x2);

			*(u_short*)&poly->u0 = *(u_short*)&src->uv0;
			*(u_short*)&poly->u1 = *(u_short*)&src->uv1;
			*(u_short*)&poly->u2 = *(u_short*)&src->uv3;
			*(u_short*)&poly->u3 = *(u_short*)&src->uv2;
			poly->clut = clut;
			poly->tpage = tpage;

			poly++;
		}
		src++;
	}
	current->primptr = (char*)poly;
}

// [D] [T]
int CarWheelRenderX(const CAR_COSMETICS& cosmetics, int wheel)
{
    const int side = wheel & 2 ? 1 : -1;
    return -cosmetics.wheelDisp[wheel].vx - side * CityLength(GameLevel, 17);
}

int CarWheelRenderY(const CAR_COSMETICS& cosmetics, const CAR_DATA* car, int wheel)
{
    return -cosmetics.wheelSize - cosmetics.wheelDisp[wheel].vy +
           (car ? WheelRestCompression(GameLevel) - car->hd.wheel[wheel].susCompression : 0);
}

// MangleWheelModels retains the disc's wheel width and UVs. Set the pose on
// a private copy so that the other axle, another car or a mirror pass can use
// the same model at a different angle.
bool BuildCarWheelMesh(CarWheelMesh& mesh, const CAR_DATA* car, int wheel, int radius)
{
    const bool rear = (wheel & 1) != 0;
    int rotation = 0;
    mesh.model = gFastWheelModelPtr;
    if (car) {
        const int id = CAR_INDEX(car);
        rotation = rear ? BackWheelRotation[id] : FrontWheelRotation[id];
        int speed = rear && car->wheelspin ? 700 : car->hd.wheel_speed >> 8;
        if (car->hd.wheel[rear ? 3 : 0].locked)
            speed = 0;
        mesh.model = speed >= -400 && speed <= 400 ? gCleanWheelModelPtr : gFastWheelModelPtr;
        if (car->ap.flags & (1 << wheel))
            mesh.model = gDamWheelModelPtr;
    }
    if (!mesh.model || mesh.model->num_vertices < 24)
        return false;
    memcpy(mesh.vertices, GET_MODEL_DATA(SVECTOR, mesh.model, vertices), sizeof(mesh.vertices));
    const int diagonal = radius * 14142 / 10000;
    const int s = FIXEDH(RSIN(rotation) * diagonal), c = FIXEDH(RCOS(rotation) * diagonal);
    const short rimY[] = {short(c), short(-s), short(-c), short(s)};
    const short rimZ[] = {short(s), short(c), short(-s), short(-c)};
    for (int i = 0; i < 4; ++i) {
        // The two face quads wind in opposite directions.
        mesh.vertices[8 + i].vy = mesh.vertices[15 - i].vy = rimY[i];
        mesh.vertices[8 + i].vz = mesh.vertices[15 - i].vz = rimZ[i];
    }
    constexpr int treadY[] = {-1, -1, 0, 0, 0, 0, 1, 1};
    constexpr int treadZ[] = {0, 0, -1, -1, 1, 1, 0, 0};
    for (int i = 0; i < 8; ++i) {
        mesh.vertices[16 + i].vy = treadY[i] * radius;
        mesh.vertices[16 + i].vz = treadZ[i] * radius;
    }
    return true;
}

void DrawCarWheels(CAR_DATA *cp, MATRIX *RearMatrix, VECTOR *pos, int zclip)
{
	MATRIX FrontMatrix;
	MATRIX SteerMatrix;
	VECTOR WheelPos;
	SVECTOR sWheelPos;

	D_CHECK_ERROR(cp < car_data, "Invalid car");
#ifdef REDRIVER2_ENHANCED
    if (QuestDrawCarAxles(*cp, *RearMatrix, *pos))
        return;
#endif

	SteerMatrix.m[0][0] = RCOS(cp->wheel_angle);
	SteerMatrix.m[0][2] = RSIN(cp->wheel_angle);
	SteerMatrix.m[1][1] = ONE;
	SteerMatrix.m[2][1] = 0;
	SteerMatrix.m[1][2] = 0;
	SteerMatrix.m[1][0] = 0;
	SteerMatrix.m[0][1] = 0;
	SteerMatrix.m[2][0] = -SteerMatrix.m[0][2];
	SteerMatrix.m[2][2] = SteerMatrix.m[0][0];

	MulMatrix0(RearMatrix, &SteerMatrix, &FrontMatrix);

    const auto& cosmetics = car_cosmetics[cp->ap.model];
    for (int wheelnum = 0; wheelnum < 4; ++wheelnum) {
        CarWheelMesh mesh;
        if (!BuildCarWheelMesh(mesh, cp, wheelnum, cosmetics.wheelSize))
            continue;
        sWheelPos.vx = CarWheelRenderX(cosmetics, wheelnum);
        sWheelPos.vz = -cosmetics.wheelDisp[wheelnum].vz;
        sWheelPos.vy = CarWheelRenderY(cosmetics, cp, wheelnum);

		gte_SetRotMatrix(RearMatrix);
		gte_ldv0(&sWheelPos);

		gte_rtv0();

		gte_stlvl(&WheelPos);

		WheelPos.vx += pos->vx;
		WheelPos.vy += pos->vy;
		WheelPos.vz += pos->vz;

		gte_SetTransVector(&WheelPos);

		if ((wheelnum & 1) == 0) 
		{
			gte_SetRotMatrix(&FrontMatrix);
		}

        DrawWheelObject(mesh.model, mesh.vertices, TransparentObject, wheelnum);
    }
}

// [D] [T]
int CarIndicatorType(const CAR_DATA* cp)
{
#ifdef REDRIVER2_ENHANCED
	if (QuestStreetEventHazards(cp)) return 2;
#endif
	if (cp->controlType == CONTROL_TYPE_PLAYER && cp->hd.wheel_speed + 199U < 0x4b0c7)
	{
		if (cp->wheel_angle < -200) return 0;
		if (cp->wheel_angle > 200) return 1;
	}
	if (cp->controlType == CONTROL_TYPE_CIV_AI && cp->ai.c.thrustState != CIV_AI_THRUST_STOP)
	{
		if (cp->ai.c.turnNode != -1) return cp->ai.c.turnDir;
		if (cp->ai.c.changeLaneIndicateCount != 0) return cp->ai.c.changeLane;
	}
	return -1;
}

bool CarBrakeLightsOn(const CAR_DATA* cp)
{
	if (cp->controlType == CONTROL_TYPE_CIV_AI) return cp->ai.c.brakeLight != 0;
	return cp->controlType == CONTROL_TYPE_PLAYER &&
		((cp->hd.wheel_speed < 0 && cp->thrust > 0) || (cp->hd.wheel_speed > 0 && cp->thrust < 0));
}

bool CarReverseLightsOn(const CAR_DATA* cp)
{
#ifdef REDRIVER2_ENHANCED
	if (QuestEventReversing(cp)) return true;
#endif
	return cp->controlType == CONTROL_TYPE_PLAYER && cp->hd.wheel_speed < 0 && cp->thrust < 0;
}

void PlayerCarFX(CAR_DATA *cp)
{
	const int indicator = CarIndicatorType(cp);
	if (indicator >= 0) AddIndicatorLight(cp, indicator);
	if (CarBrakeLightsOn(cp)) AddBrakeLight(cp);
	if (CarReverseLightsOn(cp)) AddReverseLight(cp);
}

// [D] [T]
void plotNewCarModel(CAR_MODEL* car, int palette
#ifdef REDRIVER2_ENHANCED
	, const QuestPaintLighting* paint = nullptr
#endif
)
{
	plotCarGlobals _pg;

	u_int lightlevel;
	u_int underIntensity;
	SVECTOR v = { 0, -4096, 0 };

	lightlevel = combointensity | 0x3000000;

	if (car == NULL)
		return;

	if (gTimeOfDay > -1)
	{
		if (gTimeOfDay < TIME_NIGHT)
			lightlevel = combointensity | 0x30000000;
		else if (gTimeOfDay == TIME_NIGHT)
			lightlevel = 0x302a2a2a;
	}

	setupLightingMatrices();

	gte_ldv0(&v);
	gte_ldrgb(&lightlevel);

	gte_nccs();

#ifdef REDRIVER2_ENHANCED
	_pg.paint = paint;
#endif
	_pg.primptr = (u_char*)current->primptr;
	_pg.intensity = 0;
	_pg.pciv_clut = (u_short*)&civ_clut[1];
	_pg.damageLevel = (u_char*)gTempCarUVPtr;

	_pg.ot = (OTTYPE*)(current->ot + 28);

	gte_strgb(&underIntensity);

	// Each body and eye has its own vertex positions and transform.
#if defined(REDRIVER2_ENHANCED) && USE_PGXP
	PGXP_BeginIndexedModel();
#endif
	// draw wheel arcs
	plotCarPolyB3(car->numB3, car->pB3, car->vlist, &_pg);
	_pg.intensity = underIntensity & 0xffffff;

	// draw car bottom
	_pg.ot = (OTTYPE*)(current->ot + 16);
	plotCarPolyFT3(car->numFT3, car->pFT3, car->vlist, &_pg);

	// draw car body
	_pg.ot = (OTTYPE*)(current->ot + 4);
	if (gTimeOfDay == TIME_NIGHT)
	{
		_pg.intensity = (combointensity & 0xfcfcf0U) >> 2;
#ifdef DYNAMIC_LIGHTING
		(gEnableDlights ? plotCarPolyGT3Lit : plotCarPolyGT3)(car->numGT3, car->pGT3, car->vlist, car->nlist, &_pg, palette);
#else
		plotCarPolyGT3nolight(car->numGT3, car->pGT3, car->vlist, &_pg, palette);
#endif // DYNAMIC_LIGHTING
	}
	else
	{
		_pg.intensity = combointensity & 0xffffff;
#ifdef DYNAMIC_LIGHTING
		(gEnableDlights ? plotCarPolyGT3Lit : plotCarPolyGT3)(car->numGT3, car->pGT3, car->vlist, car->nlist, &_pg, palette);
#else
		plotCarPolyGT3(car->numGT3, car->pGT3, car->vlist, car->nlist, &_pg, palette);
#endif
	}

	current->primptr = (char*)_pg.primptr;

	restoreLightingMatrices();
}

// [A]
void startBuildNewCars(int isSpecial)
{
	if(isSpecial)
		baseSpecCP = whichCP;
	else
		whichCP = 0;
}


#if USE_PC_FILESYSTEM
static char* CarModelTypeNames[] = {
	"CLEAN",
	"DAMAGED",
	"LOW",
};

// [A] loads car model from file
char* LoadCarModelFromFile(char* dest, int modelNumber, int type)
{
	char* mem;
	char filename[64];

	sprintf(filename, "LEVELS\\%s\\CARMODEL_%d_%s.MDL", LevelNames[GameLevel], modelNumber, CarModelTypeNames[type - 1]);
	if (FileExists(filename))
	{
		mem = (char*)(dest ? dest : (_other_buffer + modelNumber * 0x10000 + (type - 1) * 0x4000));

		// get model from file
		Loadfile(filename, mem);
		return mem;
	}

	return NULL;
}
#endif

// [D] [T]
MODEL* GetCarModel(char* src, char** dest, int KeepNormals)
{
	int size;
	MODEL* model;
	char* mem;

	model = (MODEL*)*dest;

	if (KeepNormals == 0)
		size = ((MODEL*)src)->normals;
	else
		size = ((MODEL*)src)->poly_block;

	// if loaded externally don't copy from source lump
	memcpy((u_char*)*dest, (u_char*)src, size);

	if (KeepNormals == 0)
		size = model->normals;
	else
		size = model->poly_block;

	//*dest += size + 2;
	*dest = (char*)((u_intptr)model + size + 3 & ~3);

#if MODEL_RELOCATE_POINTERS
	model->vertices += (int)model;
	model->normals += (int)model;
	model->poly_block = (int)src + model->poly_block;

	if (KeepNormals == 0)
		model->point_normals = 0;
	else
		model->point_normals += (int)model;
#else
	if (KeepNormals == 0)
		model->point_normals = 0;

	model->instance_number = -1;
#endif
	return model;
}

// [D] [T] [A]
void buildNewCarFromModel(int index, int detail, char* polySrc, MODEL* model, bool lowDetailOnly)
{
	int newNumPolys;
	int i, pass;
	ushort clut;
	u_char ptype, carid;
	u_char *polyList;
	CAR_POLY* cp;
	CAR_MODEL* car;
	MODEL* polySrcModel;

	#ifdef REDRIVER2_ENHANCED
    if (detail) {
        lampFaces[index].clear();
        roofBars[index] = {};
    }
#endif
    polySrcModel = (MODEL*)polySrc;
	car = detail ? &NewCarModel[index] : &NewLowCarModel[index];

	if (polySrcModel == NULL || (polySrcModel->shape_flags & 0xfffffff) > 0x800000)
	{
		car->numGT3 = 0;
		car->numFT3 = 0;
		car->numB3 = 0;
#ifdef REDRIVER2_ENHANCED
		bodyNormals[detail ? 1 : 0][index] = BodyNormals();
		bodyNormals[detail ? 1 : 0][index].generation = ++bodyNormalsGeneration;
#endif
		return;
	}

	model->instance_number = -1;
	polySrcModel->instance_number = -1;

	// Driver 1 civilian bodies have one normal per polygon and no vertex-normal table.
	const bool faceNormals = IsDriver1City(GameLevel) && !model->num_point_normals &&
		model->num_polys <= MAX_DENTING_VERTS &&
		model->poly_block - model->normals == model->num_polys * sizeof(SVECTOR);
	if (faceNormals)
	{
		model->point_normals = model->normals;
		model->num_point_normals = model->num_polys;
	}

	car->vlist = GET_MODEL_DATA(SVECTOR, model, vertices);
	car->nlist = GET_MODEL_DATA(SVECTOR, model, point_normals);
;
	for (pass = 0; pass < 3; pass++)
	{
		polyList = GET_RELOC_MODEL_DATA(u_char, polySrcModel, poly_block);

		if (pass == 1)
			car->pFT3 = carPolyBuffer + whichCP;
		else if (pass == 0)
			car->pGT3 = carPolyBuffer + whichCP;
		else if (pass == 2)
			car->pB3 = carPolyBuffer + whichCP;

		newNumPolys = whichCP;

		for (i = 0; newNumPolys < MAX_CAR_POLYS && i < model->num_polys; i++)
		{
			ptype = *polyList;

			cp = carPolyBuffer + newNumPolys;

			switch (ptype & 0x1f) 
			{
				case 0:
				case 18:
					if (pass == 2)	// F3
					{
						cp->vindices = M_INT_4R(polyList[1], polyList[2], polyList[3], 0);
						cp->originalindex = i;

						newNumPolys++;
					}
					break;
				case 1:
				case 19:
					if (pass == 2)	// F4
					{
						cp->vindices = M_INT_4R(polyList[4], polyList[5], polyList[6], 0); 
						cp->originalindex = i;

						cp++;

						cp->vindices = M_INT_4R(polyList[4], polyList[6], polyList[7], 0);
						cp->originalindex = i;

						newNumPolys += 2;
					}
					break;
				case 20:
					if (pass == 1)	// FT3
					{
						POLYFT3* pft3 = (POLYFT3*)polyList;
									
						cp->vindices = M_INT_4R(pft3->v0, pft3->v1, pft3->v2, 0);
						cp->clut_uv0 = M_INT_2(texture_cluts[pft3->texture_set][pft3->texture_id], *(ushort*)&pft3->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[pft3->texture_set], *(ushort*)&pft3->uv1);
						cp->uv3_uv2 = *(ushort*)&pft3->uv2;
						cp->originalindex = i;

						newNumPolys++;
					}
					break;
				case 21:
					if (pass == 1)	// FT4
					{
						POLYFT4* pft4 = (POLYFT4*)polyList;

						cp->vindices = M_INT_4R(pft4->v0, pft4->v1, pft4->v2, 0);
						cp->clut_uv0 = M_INT_2(texture_cluts[pft4->texture_set][pft4->texture_id], *(ushort *)&pft4->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[pft4->texture_set], *(ushort*)&pft4->uv1);
						cp->uv3_uv2 = *(ushort*)&pft4->uv2;
						cp->originalindex = i;

						cp++;
						
						cp->vindices = M_INT_4R(pft4->v0, pft4->v2, pft4->v3, 0);
						cp->clut_uv0 = M_INT_2(texture_cluts[polyList[1]][polyList[2]], *(ushort*)&pft4->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[polyList[1]], *(ushort*)&pft4->uv2);
						cp->uv3_uv2 = *(ushort*)&pft4->uv3;
						cp->originalindex = i;

						newNumPolys += 2;
					}
					break;
				case 22:
					if (pass == 0) // GT3
					{
						POLYGT3* pgt3 = (POLYGT3*)polyList;
							
						carid = GetCarPalIndex(pgt3->texture_set);
						clut = (carid - 1) * carPaletteStride + pgt3->texture_id * 6;

						civ_clut[carid][pgt3->texture_id][0] = texture_cluts[pgt3->texture_set][pgt3->texture_id];
						
						cp->vindices = M_INT_4R(pgt3->v0, pgt3->v1, pgt3->v2, 0);
						cp->nindices = faceNormals ? M_INT_4R(i, i, i, 0) : M_INT_4R(pgt3->n0, pgt3->n1, pgt3->n2, 0);
						cp->clut_uv0 = M_INT_2(clut, *(ushort*)&pgt3->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[pgt3->texture_set], *(ushort *)&pgt3->uv1);
						cp->uv3_uv2 = *(ushort *)&pgt3->uv2;
						cp->originalindex = i;

						newNumPolys++;
					}
					break;
				case 23:
					if (pass == 0)  // GT4
					{
						POLYGT4* pgt4 = (POLYGT4*)polyList;

						carid = GetCarPalIndex(pgt4->texture_set);
						clut = (carid - 1) * carPaletteStride + pgt4->texture_id * 6;

						civ_clut[carid][pgt4->texture_id][0] = texture_cluts[pgt4->texture_set][pgt4->texture_id];

						cp->vindices = M_INT_4R(pgt4->v0, pgt4->v1, pgt4->v2, 0);
						cp->nindices = faceNormals ? M_INT_4R(i, i, i, 0) : M_INT_4R(pgt4->n0, pgt4->n1, pgt4->n2, 0);
						cp->clut_uv0 = M_INT_2(clut, *(ushort*)&pgt4->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[pgt4->texture_set], *(ushort*)&pgt4->uv1);
						cp->uv3_uv2 = *(ushort*)&pgt4->uv2;
						cp->originalindex = i;

						cp++;

						cp->vindices = M_INT_4R(pgt4->v0, pgt4->v2, pgt4->v3, 0);
						cp->nindices = faceNormals ? M_INT_4R(i, i, i, 0) : M_INT_4R(pgt4->n0, pgt4->n2, pgt4->n3, 0);
						cp->clut_uv0 = M_INT_2(clut, *(ushort*)&pgt4->uv0);
						cp->tpage_uv1 = M_INT_2(texture_pages[pgt4->texture_set], *(ushort *)&pgt4->uv2);
						cp->uv3_uv2 = *(ushort *)&pgt4->uv3;
						cp->originalindex = i;

						newNumPolys += 2;
					}
			}

			polyList += PolySizes[ptype & 0x1f];
		}

		if (pass == 1) 
			car->numFT3 = newNumPolys - whichCP;
		else if (pass == 0)
			car->numGT3 = newNumPolys - whichCP;
		else if (pass == 2) 
			car->numB3 = newNumPolys - whichCP;

		whichCP = newNumPolys;
	}
#ifdef REDRIVER2_ENHANCED
    BuildBodyNormals(index, detail, model, *car);
    // Streamed special cars publish their clean pointer after both meshes are built.
    if (detail || lowDetailOnly)
        DriverSeat::prepare(index, *model, *car, GET_RELOC_MODEL_DATA(u_char, polySrcModel, poly_block));
#endif
}

// [D] [T]
void MangleWheelModels(void)
{
	UV_INFO tmpUV2;
	u_char tmpUV;
	u_int v0, v1, v2;
	POLYFT4*src;
	MODEL *m;
	int i, j;

	for (i = 0; i < 3; i++)
	{
		if (i == 1)
			m = gFastWheelModelPtr;
		else if (i == 2)
			m = gDamWheelModelPtr;
		else
			m = gCleanWheelModelPtr;

		// do some fuckery swaps
		src = GET_MODEL_DATA(POLYFT4, m, poly_block);
		
		v0 = *(u_int *)&src[2].v0;
		v1 = *(u_int *)&src[2].uv0;
		v2 = *(u_int *)&src[2].uv2;
		*(u_int *)src = *(u_int *)(src + 2);
		*(u_int *)&src->v0 = v0;
		*(u_int *)&src->uv0 = v1;
		*(u_int *)&src->uv2 = v2;
		src->color = src[2].color;

		v0 = *(u_int *)&src[3].v0;
		v1 = *(u_int *)&src[3].uv0;
		v2 = *(u_int *)&src[3].uv2;
		*(u_int *)(src + 1) = *(u_int *)(src + 3);
		*(u_int *)&src[1].v0 = v0;
		*(u_int *)&src[1].uv0 = v1;
		*(u_int *)&src[1].uv2 = v2;
		src[1].color = src[3].color;

		v0 = *(u_int *)&src[4].v0;
		v1 = *(u_int *)&src[4].uv0;
		v2 = *(u_int *)&src[4].uv2;
		*(u_int *)(src + 2) = *(u_int *)(src + 4);
		*(u_int *)&src[2].v0 = v0;
		*(u_int *)&src[2].uv0 = v1;
		*(u_int *)&src[2].uv2 = v2;
		src[2].color = src[4].color;

		v0 = *(u_int *)&src[6].v0;
		v1 = *(u_int *)&src[6].uv0;
		v2 = *(u_int *)&src[6].uv2;
		*(u_int *)(src + 3) = *(u_int *)(src + 6);
		*(u_int *)&src[3].v0 = v0;
		*(u_int *)&src[3].uv0 = v1;
		*(u_int *)&src[3].uv2 = v2;
		src[3].color = src[6].color;

		src[2].v2 = 23;
		src[2].v3 = 22;
		src[3].v0 = 21;
		src[3].v1 = 20;
		src[3].v2 = 19;
		src[3].v3 = 18;
		src[2].v1 = 17;
		src[2].v0 = 16;

		tmpUV = (src->uv0.u + src->uv2.u) / 2;
		src[3].uv3.u = tmpUV;
		src[3].uv2.u = tmpUV;
		src[3].uv1.u = tmpUV;
		src[3].uv0.u = tmpUV;
		src[2].uv3.u = tmpUV;
		src[2].uv2.u = tmpUV;
		src[2].uv1.u = tmpUV;
		src[2].uv0.u = tmpUV;

		tmpUV = (src->uv0.v + src->uv2.v) / 2;
		src[3].uv3.v = tmpUV;
		src[3].uv2.v = tmpUV;
		src[3].uv1.v = tmpUV;
		src[3].uv0.v = tmpUV;
		src[2].uv3.v = tmpUV;
		src[2].uv2.v = tmpUV;
		src[2].uv1.v = tmpUV;
		src[2].uv0.v = tmpUV;

		m->num_polys = 4;

		for (j = 0; j < 2; j++)
		{
			tmpUV2 = src->uv0;
			
			src->uv0 = src->uv1;
			src->uv1 = src->uv2;
			src->uv2 = src->uv3;
			src->uv3 = tmpUV2;

			src++;
		}

	}

	// HACK: Show clean model only in Rio.
	//if (GameLevel == 3) 
	//	gFastWheelModelPtr = gCleanWheelModelPtr;
}

u_short GetPedestrianClut(const TEXTURE_DETAILS& texture, int palette)
{
	const unsigned slot = (u_char)texture.texture_number;
	if (palette <= 0 || palette >= 6 || slot >= TEXTURE_PALETTES_PER_PAGE)
		return texture.clutid;

	// Driver 1 shares clothing textures with its resident car pages. Its
	// other pedestrian textures, including the donor head, use their base CLUT.
	int bank = 0;
	if (IsDriver1City(GameLevel))
	{
		bank = GetCarPalIndex((u_char)texture.texture_page);
		if (!bank)
			return texture.clutid;
	}
	const u_short clut = civ_clut[bank][slot][palette];
	return clut ? clut : texture.clutid;
}

// [D] [T]
void ProcessPalletLump(char *lump_ptr, int lump_size)
{
	ushort clutValue;
	int *buffPtr;
	int texnum;
	int palette;
	u_short *clutTablePtr;
	u_short clutTable[320];
	int tpageindex;
	int total_cluts;
	int clut_number;

	total_cluts = *(int*)lump_ptr;
	
	if (total_cluts == 0)
		return;

	buffPtr = (int*)(lump_ptr + 4);
	clutTablePtr = (u_short*)clutTable;

	while (*buffPtr != -1)
	{
		palette = buffPtr[0];
		texnum = buffPtr[1];
		tpageindex = buffPtr[2];
		clut_number = buffPtr[3];
		buffPtr += 4;

		if (clut_number == -1)
		{
			// store clut
			LoadImage(&clutpos, (u_long*)buffPtr);
			buffPtr += 8;

			clutValue = GetClut(clutpos.x, clutpos.y);
			IncrementClutNum(&clutpos);

			*clutTablePtr++ = clutValue;			
		}
		else
		{
			// use stored clut
			clutValue = clutTable[clut_number];
		}

		civ_clut[GetCarPalIndex(tpageindex)][texnum][palette + 1] = clutValue;
	}
}

#ifdef REDRIVER2_ENHANCED
// view is the body's model-to-eye rotation, as loaded into the GTE for its vertices.
static void DrawQuestCarPaint(CAR_MODEL* car, const CAR_DATA* cp, const MATRIX& view, int detail, int palette)
{
	if (unsigned(cp->id) >= MAX_CARS)
		return;
	const float dx = camera_position.vx - cp->hd.where.t[0];
	const float dy = -camera_position.vy - cp->hd.where.t[1];
	const float dz = camera_position.vz - cp->hd.where.t[2];
	const float distance = sqrtf(dx*dx + dy*dy + dz*dz);
	// Gloss and sky reflections fade out before the distance the original switched to low detail.
	const float fade = fmaxf(0.f, fminf(1.f, 3.f * (1.f - distance / CAR_LOD_SWITCH_DISTANCE)));

	int count;
	const SVECTOR* normals = CurrentBodyNormals(cp->ap.model, detail, cp->id, car->vlist, count);
	static signed char eyeNormals[CarNormals::maxSlots][4];
	for (int i = 0; i < count; ++i)
	{
		const SVECTOR& n = normals[i];
		float e[3];
		for (int axis = 0; axis < 3; ++axis)
			e[axis] = float(view.m[axis][0]) * n.vx + float(view.m[axis][1]) * n.vy + float(view.m[axis][2]) * n.vz;
		const float length = sqrtf(e[0]*e[0] + e[1]*e[1] + e[2]*e[2]);
		// The normals point outwards for a body at -v (see BuildBodyNormals); view draws v.
		const float scale = length > 0.f ? -127.f / length : 0.f;
		for (int axis = 0; axis < 3; ++axis)
			eyeNormals[i][axis] = (signed char)lroundf(e[axis] * scale);
		eyeNormals[i][3] = 0;
	}

	QuestPaintLighting paint;
	paint.normals = eyeNormals;
	paint.colours = UseDaylightPaint() ? nullptr : carSlotColour[cp->id];
	paint.fade = GameLevel == CITY_GARAGE ? 0.f : fade;
	plotNewCarModel(car, palette, &paint);
}
#endif

static SVECTOR CarModelOrigin(const CAR_DATA* car)
{
	SVECTOR cog = car->ap.carCos->cog;
	// The mini-car transform scales vertices around the original centre of gravity.
	if (ActiveCheats.cheat13)
	{
		cog.vx *= 2;
		cog.vy *= 2;
		cog.vz *= 2;
	}
	return cog;
}

// [D] [T]
void DrawCarObject(CAR_MODEL* car, MATRIX* matrix, VECTOR* pos, int palette, CAR_DATA* cp, int detail)
{
	VECTOR modelLocation;
	SVECTOR cog = CarModelOrigin(cp);

	gte_SetRotMatrix(matrix);
	gte_SetTransVector(pos);

	gte_ldv0(&cog);

	gte_rtv0tr();

	gte_stlvnl(&modelLocation);

	gte_SetTransVector(&modelLocation);

#ifdef REDRIVER2_ENHANCED
	DrawQuestCarPaint(car, cp, *matrix, detail, palette);
#else
	plotNewCarModel(car, palette);
#endif
}

#ifdef REDRIVER2_ENHANCED
static void markBodyPackets(char* first, int id)
{
    while (first < current->primptr) {
        auto* packet = reinterpret_cast<P_TAG*>(first);
        QuestSetCarShadowOwner(packet, id + 1);
        first += (P_LEN + getlen(packet)) * sizeof(u_int);
    }
}

void DrawCarBodyFromSeat(CAR_DATA& car, CAR_MODEL& mesh, bool full, MATRIX& matrix, const QuestEyePoint& origin)
{
    const size_t bytes = mesh.numB3*sizeof(POLY_F3) + mesh.numFT3*sizeof(POLY_FT3) + mesh.numGT3*sizeof(CarBodyPrim);
    if (!bytes || current->primtab + PRIMTAB_SIZE - current->primptr < ptrdiff_t(bytes + 8800)) return;
    ComputeCarLightingLevels(&car, full);
    FindCarLightFade(&matrix);
    gTempCarUVPtr = full ? gTempHDCarUVDump[car.id] : gTempLDCarUVDump[car.id];
    char* first = current->primptr;
    VECTOR pos{int(lroundf(origin.x)), int(lroundf(origin.y)), int(lroundf(origin.z))};
    gte_SetRotMatrix(&matrix);
    gte_SetTransVector(&pos);
    PGXP_SetTranslationFraction(origin.x-pos.vx, origin.y-pos.vy, origin.z-pos.vz);
    DrawQuestCarPaint(&mesh, &car, matrix, full, car.ap.palette);
    PGXP_SetTranslationFraction(0, 0, 0);
    markBodyPackets(first, car.id);
}
#endif

// [D] [T] [A]
static void EmitEngineSmoke(CAR_DATA* cp)
{
	int doSmoke = 0;

	const int WheelSpeed = cp->hd.speed * 8192;
	int maxDamage = MaxPlayerDamage[0];

	if (cp->controlType == CONTROL_TYPE_PLAYER)
	{
		if(*cp->ai.padid >= 0 && *cp->ai.padid < 2)
			maxDamage = MaxPlayerDamage[*cp->ai.padid];
	}

	if (cp->totalDamage >= maxDamage)
	{
		if (WheelSpeed + 59999U < 119999)
			AddFlamingEngine(cp);

		doSmoke = 2;
	}
	else
	{
		if (cp->ap.damage[0] > 2000 || cp->ap.damage[1] > 2000)
		{
			if (cp->ap.damage[0] > 3000 || cp->ap.damage[1] > 3000)
				doSmoke = 2;
			else
				doSmoke = 1;
		}
	}

	if (doSmoke && WheelSpeed + 399999U < 1199999)
		AddSmokingEngine(cp, doSmoke - 1, WheelSpeed);

#if ENABLE_GAME_ENCHANCEMENTS
	AddExhaustSmoke(cp, doSmoke > 1, WheelSpeed);
#endif
}

#ifdef REDRIVER2_ENHANCED
void StepQuestCarSmoke()
{
	// Use the same pool for exhaust and damage smoke regardless of head direction.
	for (int i = 0; i < MAX_CARS; ++i)
	{
		CAR_DATA* cp = &car_data[i];
		if (cp->controlType == CONTROL_TYPE_NONE) continue;
		const int dx = cp->hd.where.t[0] - MainPlayer.pos[0];
		const int dz = cp->hd.where.t[2] - MainPlayer.pos[2];
		const int radius = CAR_LOD_SWITCH_DISTANCE;
		if (ABS(dx) < radius && ABS(dz) < radius && dx*dx + dz*dz < radius*radius)
			EmitEngineSmoke(cp);
	}
}
#endif

bool CarNightLightsOn(const CAR_DATA* cp)
{
	if (!gLightsOn || lightsOnDelay[cp->id]) return false;
	if (cp->controlType != CONTROL_TYPE_CIV_AI) return !SilenceThisCar(cp->id);
	return cp->ai.c.thrustState != CIV_AI_THRUST_STOP ||
		(cp->ai.c.ctrlState != CIV_AI_CTRL_PARKED && cp->ai.c.ctrlState != CIV_AI_CTRL_EMPTY &&
		 cp->ai.c.ctrlState != CIV_AI_CTRL_STOP_AT_NODE);
}

void DrawCar(CAR_DATA* cp, int view)
{
	int yVal;
	int oboxLenSq;
	CAR_MODEL* CarModelPtr;
	int model;
	CVECTOR col;
	SVECTOR d;
	VECTOR pos, dist;
	VECTOR corners[4];
	MATRIX workmatrix;

	D_CHECK_ERROR(cp < car_data, "Invalid car");

#ifdef REDRIVER2_ENHANCED
    QuestAppearance::Draw appearance(QuestAppearance::car(cp->id));
    if (!QuestAppearance::drawing) return;
#endif
	model = cp->ap.model;

	// draw car lights in for InCar camera
	if (CameraInsideCar(view, cp))
	{
#ifndef REDRIVER2_ENHANCED
		if (cp->ap.damage[0] < 500)
			LeftLight = 2;
		else if (cp->ap.damage[0] < 1000)
			LeftLight = 1;
		else
			LeftLight = 0;

		if (cp->ap.damage[1] < 500)
			RightLight = 2;
		else if (cp->ap.damage[1] < 1000)
			RightLight = 1;
		else
			RightLight = 0;

		if (gLightsOn == 0)
			return;

		if (lightsOnDelay[cp->id])
			return;

		col.r = 128;
		col.g = 120;
		col.b = 110;

		PlacePoolForCar(cp, &col, 1, 1);
#endif
		return;
	}

	pos.vx = cp->hd.where.t[0];
	pos.vz = cp->hd.where.t[2];
	pos.vy = -cp->hd.where.t[1];

	SetFrustrumMatrix();

	if (FrustrumCheck(&pos, 800) == -1)
		return;

	// corners for frustrum checking of big cars
	corners[0].vx = corners[1].vx = pos.vx + cp->hd.oBox.radii[0].vx;
	corners[0].vx += cp->hd.oBox.radii[2].vx;
	corners[1].vx -= cp->hd.oBox.radii[2].vx;

	corners[2].vx = corners[3].vx = pos.vx - cp->hd.oBox.radii[0].vx;
	corners[2].vx += cp->hd.oBox.radii[2].vx;
	corners[3].vx -= cp->hd.oBox.radii[2].vx;

	corners[0].vz = corners[1].vz = pos.vz + cp->hd.oBox.radii[0].vz;
	corners[0].vz += cp->hd.oBox.radii[2].vz;
	corners[1].vz -= cp->hd.oBox.radii[2].vz;

	corners[2].vz = corners[3].vz = pos.vz - cp->hd.oBox.radii[0].vz;
	corners[2].vz += cp->hd.oBox.radii[2].vz;
	corners[3].vz -= cp->hd.oBox.radii[2].vz;

	corners[3].vy = pos.vy;
	corners[2].vy = pos.vy;
	corners[1].vy = pos.vy;
	corners[0].vy = pos.vy;

	if (FrustrumCheck(corners, 0) == -1 &&
		FrustrumCheck(corners + 1, 0) == -1 &&
		FrustrumCheck(corners + 2, 0) == -1 &&
		FrustrumCheck(corners + 3, 0) == -1)
	{
		return;
	}

	d.vx = cp->hd.oBox.location.vx - camera_position.vx;
	d.vy = -camera_position.vy - cp->hd.oBox.location.vy;
	d.vz = cp->hd.oBox.location.vz - camera_position.vz;

	dist.vx = d.vx * cp->hd.oBox.radii[0].vx + d.vy * cp->hd.oBox.radii[0].vy + d.vz * cp->hd.oBox.radii[0].vz;

	if (dist.vx < 0)
		dist.vx = -dist.vx;

	dist.vy = d.vx * cp->hd.oBox.radii[1].vx + d.vy * cp->hd.oBox.radii[1].vy + d.vz * cp->hd.oBox.radii[1].vz;
	if (dist.vy < 0)
		dist.vy = -dist.vy;

	dist.vz = d.vx * cp->hd.oBox.radii[2].vx + d.vy * cp->hd.oBox.radii[2].vy + d.vz * cp->hd.oBox.radii[2].vz;
	if (dist.vz < 0)
		dist.vz = -dist.vz;

	oboxLenSq = cp->hd.oBox.length[0];

	if (dist.vx < oboxLenSq * oboxLenSq)
	{
		oboxLenSq = cp->hd.oBox.length[1];

		if (dist.vy < oboxLenSq * oboxLenSq)
		{
			oboxLenSq = cp->hd.oBox.length[2];

			if (dist.vz < oboxLenSq * oboxLenSq)
				return;
		}
	}

	pos.vx -= camera_position.vx;
	pos.vy -= camera_position.vy;
	pos.vz -= camera_position.vz;

	Apply_Inv_CameraMatrix(&pos);

	MulMatrix0(&inv_camera_matrix, &cp->hd.drawCarMat, &workmatrix);

	// [A] there was mini cars cheat
	// we need full blown mini cars with physics support
	if (ActiveCheats.cheat13 != 0)
	{
		int i;
		for (i = 0; i < 3; i++)
		{
			workmatrix.m[i][0] >>= 1;
			workmatrix.m[i][1] >>= 1;
			workmatrix.m[i][2] >>= 1;
		}
	}

	// to check if car is flipped
	yVal = cp->hd.where.m[1][1];

	const bool closeDetail = (pos.vz <= CAR_LOD_SWITCH_DISTANCE && !gForceLowDetailCars) || cp->controlType == CONTROL_TYPE_PLAYER;
#ifdef REDRIVER2_ENHANCED
	const bool fullModel = gCarCleanModelPtr[model] != NULL;
	if (!fullModel && !gCarLowModelPtr[model])
		return;

	// Budget for every face, including those which will subsequently be culled.
	const CAR_MODEL& body = fullModel ? NewCarModel[model] : NewLowCarModel[model];
	size_t meshBytes = body.numB3 * sizeof(POLY_F3) + body.numFT3 * sizeof(POLY_FT3) + body.numGT3 * sizeof(CarBodyPrim);
	if (fullModel)
	{
		const int wheelFaces = MAX(gDamWheelModelPtr->num_polys, MAX(gCleanWheelModelPtr->num_polys, gFastWheelModelPtr->num_polys));
		meshBytes += 4 * wheelFaces * sizeof(POLY_FT4);
	}
	// Keep the existing packet headroom for lights, shadows and later draws.
	if (current->primtab + PRIMTAB_SIZE - current->primptr < ptrdiff_t(meshBytes + 8800))
		return;
#else
	const bool fullModel = closeDetail;
	if (closeDetail) EmitEngineSmoke(cp);
#endif
	num_cars_drawn++;
	bool drawContactShadow = closeDetail || pos.vz < 8000;
#ifdef REDRIVER2_ENHANCED
	if (QuestCarHasSunShadow(cp->id)) drawContactShadow = false;
#endif
	if (drawContactShadow)
	{
		SetShadowPoints(cp, corners);
		PlaceShadowForCar(corners, closeDetail ? 4 : 0, closeDetail ? 10 : 0, yVal < 0 ? 0 : 2);
	}
#ifdef REDRIVER2_ENHANCED
	char* bodyPackets = current->primptr;
#endif
	if (fullModel)
	{
		ComputeCarLightingLevels(cp, 1);

		gTempCarUVPtr = gTempHDCarUVDump[cp->id];
		CarModelPtr = &NewCarModel[model];
		CarModelPtr->vlist = gTempCarVertDump[cp->id];
		CarModelPtr->nlist = gTempCarVertDump[cp->id];

		FindCarLightFade(&workmatrix);

		DrawCarObject(CarModelPtr, &workmatrix, &pos, cp->ap.palette, cp, 1);

		if (ActiveCheats.cheat13 != 0)
		{
			MulMatrix0(&inv_camera_matrix, &cp->hd.drawCarMat, &workmatrix);
		}

		DrawCarWheels(cp, &workmatrix, &pos, view);
	}
	else
	{
		CarModelPtr = &NewLowCarModel[model];
		CarModelPtr->nlist = gTempCarVertDump[cp->id];

		gTempCarUVPtr = gTempLDCarUVDump[cp->id];

		ComputeCarLightingLevels(cp, 0);

		FindCarLightFade(&workmatrix);

		DrawCarObject(CarModelPtr, &workmatrix, &pos, cp->ap.palette, cp, 0);
	}

#ifdef REDRIVER2_ENHANCED
	// The body and wheel routines emit contiguous PSX packets. The contact
	// shadow precedes them and the separate light/smoke effects follow them.
	markBodyPackets(bodyPackets, cp->id);
#endif
	TransparentObject = 0;

	if (cp->controlType == CONTROL_TYPE_PLAYER)
		PlayerCarFX(cp);
	else if (cp->controlType == CONTROL_TYPE_CIV_AI)
		CivCarFX(cp);

	if (CarNightLightsOn(cp))
		AddNightLights(cp);

#ifdef REDRIVER2_ENHANCED
    if (QuestIsStreetPatrol(cp)) {
        AddCopCarLight(cp);
        return;
    }
#endif
	if(CarHasSiren(cp->ap.model))
	{
		if ((IS_ROADBLOCK_CAR(cp) || cp->controlType == CONTROL_TYPE_PURSUER_AI) ||		// any regular cop car including roadblock
			gInGameCutsceneActive && cp->controlType == CONTROL_TYPE_CUTSCENE && force_siren[CAR_INDEX(cp)] != 0 ||		// any car with siren in cutscene
			gCurrentMissionNumber == 26 && cp->controlType == CONTROL_TYPE_CUTSCENE && cp->ap.model == SPECIAL_CAR_SLOT)				// Vegas ambulance
		{
			if (cp->controlType != CONTROL_TYPE_PURSUER_AI || cp->ai.p.dying < 75)
				AddCopCarLight(cp);
		}
	}
}

// [D] [T]
char GetCarPalIndex(int tpage)
{
	int i;

	const int banks = IsDriver1City(GameLevel) ? 10 : 8;
	for (i = 0; i < banks; i++)
	{
		if (tpage == carTpages[GameLevel][i])
			return i;
	}

	return 0;
}
