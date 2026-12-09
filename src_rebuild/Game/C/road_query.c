#include "driver2.h"
#include "dr2roads.h"

static sdPlane* RoadPlane(sdPlane* planes, int count, int index)
{
	return unsigned(index) < unsigned(count) && planes[index].surface >= 32 ? &planes[index] : nullptr;
}

static sdPlane* FirstRoadInTree(const sdNode* node, sdPlane* planes, int planeCount)
{
	while (node->value < 0)
	{
		if (sdPlane* road = FirstRoadInTree(node + 1, planes, planeCount))
			return road;
		if (node->n.offset <= 0)
			return nullptr;
		node += node->n.offset;
	}
	// The 0x7fff leaf falls through to the next height layer.
	return RoadPlane(planes, planeCount, node->value);
}

sdPlane* FindCellRoadPlane(short* map, int cellIndex, bool demoFormat)
{
	if (!map || map[0] != 2)
		return nullptr;
	const int reference = map[4 + cellIndex];
	if (reference == -1)
		return nullptr;

	auto* bytes = reinterpret_cast<char*>(map);
	auto* planes = reinterpret_cast<sdPlane*>(bytes + map[1]);
	const int planeCount = (map[2] - map[1]) / int(sizeof(sdPlane));
	if (planeCount <= 0)
		return nullptr;
	if (!(reference & 0xe000))
		return RoadPlane(planes, planeCount, reference);

	// Alpha 1.6 and the retail game use different bits to mark a cell with a road.
	if (!(reference & (demoFormat ? 0x2000 : 0x8000)))
		return nullptr;
	const auto* nodes = reinterpret_cast<const sdNode*>(bytes + map[3]);
	const int nodeMask = demoFormat ? 0x1fff : 0x3fff;
	const auto roadAt = [&](int ref) {
		if (ref & 0x4000)
			return FirstRoadInTree(nodes + (ref & nodeMask), planes, planeCount);
		return RoadPlane(planes, planeCount, ref);
	};

	const bool layered = demoFormat ? (reference & 0x8000) != 0 : (reference & 0x6000) == 0x2000;
	if (!layered)
		return roadAt(reference);

	const auto* layers = reinterpret_cast<const short*>(bytes + map[2]);
	const int layerWords = (map[3] - map[2]) / int(sizeof(short));
	for (int i = reference & 0x1fff; i + 1 < layerWords; i += 2)
	{
		if (sdPlane* road = roadAt(layers[i + 1]))
			return road;
		if (layers[i] == -0x8000)
			break;
	}
	return nullptr;
}
