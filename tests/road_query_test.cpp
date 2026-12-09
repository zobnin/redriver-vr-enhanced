#include "driver2.h"
#include "C/dr2roads.h"
#include <cstddef>
#include <cstdio>
#include <initializer_list>

struct MapFixture
{
	short header[4];
	short cells[2];
	sdPlane planes[3];
	short layers[8];
	sdNode nodes[3];
};

#define CHECK(expression) do { if (!(expression)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expression); return 1; } } while (false)

int main()
{
	MapFixture map{};
	map.header[0] = 2;
	map.header[1] = offsetof(MapFixture, planes);
	map.header[2] = offsetof(MapFixture, layers);
	map.header[3] = offsetof(MapFixture, nodes);
	map.planes[0].surface = SURF_GRASS;
	map.planes[1].surface = 32;
	map.planes[2].surface = 43;
	map.nodes[0].n.node = -1;
	map.nodes[0].n.offset = 2;
	map.nodes[1].value = 0x7fff;
	map.nodes[2].value = 2;

	for (bool demo : {false, true})
	{
		auto query = [&](int ref) {
			map.cells[1] = static_cast<short>(ref);
			return FindCellRoadPlane(map.header, 1, demo);
		};
		CHECK(query(1) == &map.planes[1]);
		CHECK(query(0) == nullptr);
		CHECK(query(-1) == nullptr);
		CHECK(query(0x4000) == nullptr);
		CHECK(query(demo ? 0x6000 : 0xc000) == &map.planes[2]);

		map.layers[0] = -200;
		map.layers[1] = 0;
		map.layers[2] = -0x8000;
		map.layers[3] = 1;
		map.layers[4] = -0x8000;
		map.layers[5] = 2;
		CHECK(query(0xa000) == &map.planes[1]);
		// The next cell has a road immediately after the end marker of this list.
		map.layers[3] = 0;
		CHECK(query(0xa000) == nullptr);
		CHECK(query(0xa004) == &map.planes[2]);
		map.layers[3] = 0x4000;
		CHECK(query(0xa000) == &map.planes[2]);
		CHECK(query(0xa008) == nullptr);
	}
	return 0;
}
